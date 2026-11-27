//==============================================================================
//
//  Copyright (c) 2025 Qualcomm Technologies, Inc.
//  All Rights Reserved.
//  Confidential and Proprietary - Qualcomm Technologies, Inc.
//
//==============================================================================

#include <cmath>
#include <ctime>
#include <fstream>
#include <iostream>
#include <numeric>
#include <queue>
#include <math.h>
#include <time.h>
#include <vector>
#include <set>
#include <algorithm>
#include <string>
#include <map>
#include <fstream>
#include <limits>

#include "DataUtil.hpp"
#include "Logger.hpp"
#include "PAL/Directory.hpp"
#include "PAL/FileOp.hpp"
#include "PAL/Path.hpp"
#include "QnnTypeMacros.hpp"
#include <random>
//#include <tokenizers_cpp.h>
//#include <sentencepiece_processor.h>


using namespace qnn;
using namespace qnn::tools;

// Scheduler configuration, matching the reference used by qai_hub_models v0.65.0
// (sd2-community/stable-diffusion-2-1 scheduler/scheduler_config.json):
//   DDIMScheduler, scaled_linear betas [0.00085, 0.012], 1000 train steps,
//   prediction_type = v_prediction, set_alpha_to_one = false, clip_sample = false,
//   steps_offset = 1, timestep_spacing = leading, eta = 0.
std::float_t beta_start = 0.00085;
std::float_t beta_end = 0.012;
std::int32_t num_train_timesteps = 1000;
std::int32_t num_inference_steps = 20;
std::int32_t steps_offset = 1;
std::vector<float> alphas_cumprod;
std::float_t final_alpha_cumprod = 1.0;
std::vector<int> timesteps;

extern std::string assets_path;

static std::vector<float> compute_alphas_cumprod() {
    // scaled_linear: betas = linspace(sqrt(beta_start), sqrt(beta_end), N) ** 2
    std::vector<float> result;
    result.reserve(num_train_timesteps);
    double sqrt_beta_start = std::sqrt(static_cast<double>(beta_start));
    double sqrt_beta_end = std::sqrt(static_cast<double>(beta_end));
    double step_size = (sqrt_beta_end - sqrt_beta_start) / (num_train_timesteps - 1);
    double cumulative_product = 1.0;
    for (int i = 0; i < num_train_timesteps; ++i) {
        double sqrt_beta = sqrt_beta_start + i * step_size;
        cumulative_product *= (1.0 - sqrt_beta * sqrt_beta);
        result.push_back(static_cast<float>(cumulative_product));
    }
    return result;
}

void  datautil::initialize_scheduler(){
    alphas_cumprod = compute_alphas_cumprod();
    // set_alpha_to_one = false -> the final step uses alphas_cumprod[0]
    final_alpha_cumprod = alphas_cumprod[0];

    // "leading" spacing: (arange(0, num_inference_steps) * step_ratio)[::-1] + steps_offset
    // For 20 steps this gives 951, 901, ..., 51, 1
    int step_ratio = num_train_timesteps / num_inference_steps;
    timesteps.clear();
    for (int i = num_inference_steps - 1; i >= 0; --i) {
        timesteps.push_back(i * step_ratio + steps_offset);
    }
}

// DDIM step (eta = 0) for a v-prediction model, equivalent to diffusers DDIMScheduler.step
std::vector<float>  datautil::step(int step, std::vector<float> sample, std::vector<float> model_output){
  int t = timesteps[step];
  int prev_t = t - num_train_timesteps / num_inference_steps;

  float alpha_prod_t = alphas_cumprod[t];
  float alpha_prod_t_prev = (prev_t >= 0) ? alphas_cumprod[prev_t] : final_alpha_cumprod;
  float sqrt_alpha_t = std::sqrt(alpha_prod_t);
  float sqrt_one_minus_alpha_t = std::sqrt(1.0f - alpha_prod_t);
  float sqrt_alpha_prev = std::sqrt(alpha_prod_t_prev);
  float sqrt_one_minus_alpha_prev = std::sqrt(1.0f - alpha_prod_t_prev);

  std::vector<float> prev_sample(sample.size());
  for (size_t i = 0; i < sample.size(); ++i) {
      // v_prediction -> predicted original sample and predicted noise
      float x0 = sqrt_alpha_t * sample[i] - sqrt_one_minus_alpha_t * model_output[i];
      float eps = sqrt_alpha_t * model_output[i] + sqrt_one_minus_alpha_t * sample[i];
      prev_sample[i] = sqrt_alpha_prev * x0 + sqrt_one_minus_alpha_prev * eps;
  }
  return prev_sample;
}

void datautil::get_timestep_embedding(int timestep, int embedding_dim, float timesteps_embeded[]) {

    uint64_t bufferSize;
    uint8_t *buffer= nullptr;
    tools::datautil::StatusCode status{tools::datautil::StatusCode::SUCCESS};
    std::string path = assets_path + "t_emb_" + std::to_string(timestep) + ".raw";
    std::tie(status, bufferSize) = tools::datautil::getFileSize(path);
    buffer = new uint8_t[bufferSize];
    status = tools::datautil::readBinaryFromFile(path, buffer, bufferSize);

    float *ptr = reinterpret_cast<float*>(buffer);
    
    for(int i = 0; i < embedding_dim; ++i){
      timesteps_embeded[i] = *(ptr + i);
    }
}

int datautil::get_timestep_value(int step) {
    if (step < 0 || step >= static_cast<int>(timesteps.size())) {
      QNN_ERROR("get_timestep_value(): step %d out of range", step);
      return 0;
    }
    return timesteps[step];
}

void fillDims(std::vector<size_t>& dims,
              uint32_t* inDimensions,
              uint32_t rank) {
  if (nullptr == inDimensions) {
    QNN_ERROR("input dimensions is nullptr");
  }
  for (size_t r = 0; r < rank; r++) {
    dims.push_back(inDimensions[r]);
  }
}

std::vector<float> datautil::run_scheduler(Qnn_Tensor_t noise_pred_cond,
              Qnn_ClientBuffer_t noise_pred_uncond,
              Qnn_Tensor_t latent_in,
              int timestep){

  int lenght = QNN_TENSOR_GET_CLIENT_BUF(latent_in).dataSize/2;
  std::vector<float> tmp_buf_noise(lenght);
  std::vector<float> tmp_buf_noise_cond(lenght);
  std::vector<float> tmp_buf_noise_uncond(lenght);
  std::vector<float> tmp_buf_latent_in(lenght);

      
  datautil::tfNToFloat<uint16_t>(
              tmp_buf_noise_cond.data(),
              reinterpret_cast<uint16_t*>(QNN_TENSOR_GET_CLIENT_BUF(noise_pred_cond).data),
              QNN_TENSOR_GET_QUANT_PARAMS(noise_pred_cond).scaleOffsetEncoding.offset,
              QNN_TENSOR_GET_QUANT_PARAMS(noise_pred_cond).scaleOffsetEncoding.scale,
             QNN_TENSOR_GET_CLIENT_BUF(noise_pred_cond).dataSize/2);

  datautil::tfNToFloat<uint16_t>(
              tmp_buf_noise_uncond.data(),
              reinterpret_cast<uint16_t*>(noise_pred_uncond.data),
              QNN_TENSOR_GET_QUANT_PARAMS(noise_pred_cond).scaleOffsetEncoding.offset,
              QNN_TENSOR_GET_QUANT_PARAMS(noise_pred_cond).scaleOffsetEncoding.scale,
              QNN_TENSOR_GET_CLIENT_BUF(noise_pred_cond).dataSize/2);

  
  datautil::tfNToFloat<uint16_t>(
              tmp_buf_latent_in.data(),
              reinterpret_cast<uint16_t*>(QNN_TENSOR_GET_CLIENT_BUF(latent_in).data),
              QNN_TENSOR_GET_QUANT_PARAMS(latent_in).scaleOffsetEncoding.offset,
              QNN_TENSOR_GET_QUANT_PARAMS(latent_in).scaleOffsetEncoding.scale,
              QNN_TENSOR_GET_CLIENT_BUF(latent_in).dataSize/2);

  //noise_pred_uncond + user_text_guidance * (noise_pred_text - noise_pred_uncond)
  for(size_t i=0; i<QNN_TENSOR_GET_CLIENT_BUF(latent_in).dataSize/2; i++){
    tmp_buf_noise[i] = tmp_buf_noise_uncond[i] +  7.5*(tmp_buf_noise_cond[i] - tmp_buf_noise_uncond[i]);
  }

  return step(timestep, std::vector<float>(tmp_buf_latent_in), std::vector<float>(tmp_buf_noise));
  
}

std::string LoadBytesFromFile(const std::string& path) {
  std::ifstream fs(path, std::ios::in | std::ios::binary);
  if (fs.fail()) {
    std::cerr << "Cannot open " << path << std::endl;
    exit(1);
  }
  fs.seekg(0, std::ios::end);
  size_t size = static_cast<size_t>(fs.tellg());
  fs.seekg(0, std::ios::beg);
  char* data = new char[size];
  fs.read(data, size);
  return data;
}


std::vector<int32_t> datautil::tokenize(std::string& file) {
    std::vector<int32_t> output;
    uint64_t bufferSize;
    uint8_t *buffer= nullptr;
    std::string path = assets_path + file;
    tools::datautil::StatusCode status{tools::datautil::StatusCode::SUCCESS};
    std::tie(status, bufferSize) = tools::datautil::getFileSize(path);
    buffer = new uint8_t[bufferSize];
    status = tools::datautil::readBinaryFromFile(path, buffer, bufferSize);
    float *ptr = reinterpret_cast<float*>(buffer);
    for(size_t i = 0; i < bufferSize/4; ++i){
      output.push_back(static_cast<int32_t>(*(ptr + i)));
    }
    return output;
}

void datautil::generateNormalNumber(float mean, float stddev, int size, float * output) {
  std::time_t currentTime = std::time(nullptr);
  std::default_random_engine generator(static_cast<unsigned int>(currentTime));
  std::normal_distribution<double> distribution(mean, stddev);
  for(int i = 0; i < size; ++i){
    output[i] = (float)distribution(generator); 
  }
}

std::tuple<datautil::StatusCode, size_t> datautil::getDataTypeSizeInBytes(Qnn_DataType_t dataType) {
  if (g_dataTypeToSize.find(dataType) == g_dataTypeToSize.end()) {
    QNN_ERROR("Invalid qnn data type provided");
    return std::make_tuple(StatusCode::INVALID_DATA_TYPE, 0);
  }
  return std::make_tuple(StatusCode::SUCCESS, g_dataTypeToSize.find(dataType)->second);
}

size_t datautil::calculateElementCount(std::vector<size_t> dims) {
  if (dims.size() == 0) {
    return 0;
  }
  return std::accumulate(dims.begin(), dims.end(), 1, std::multiplies<size_t>());
}

std::tuple<datautil::StatusCode, size_t> datautil::calculateLength(std::vector<size_t> dims,
                                                                   Qnn_DataType_t dataType) {
  if (dims.size() == 0) {
    QNN_ERROR("dims.size() is zero");
    return std::make_tuple(StatusCode::INVALID_DIMENSIONS, 0);
  }
  StatusCode returnStatus{StatusCode::SUCCESS};
  size_t length{0};
  std::tie(returnStatus, length) = getDataTypeSizeInBytes(dataType);
  if (StatusCode::SUCCESS != returnStatus) {
    return std::make_tuple(returnStatus, 0);
  }
  length *= calculateElementCount(dims);
  return std::make_tuple(StatusCode::SUCCESS, length);
}

std::tuple<datautil::StatusCode, size_t> datautil::getFileSize(std::string filePath) {
  std::ifstream in(filePath, std::ifstream::binary);
  if (!in) {
    QNN_ERROR("Failed to open input file: %s", filePath.c_str());
    return std::make_tuple(StatusCode::FILE_OPEN_FAIL, 0);
  }
  in.seekg(0, in.end);
  const size_t length = in.tellg();
  in.seekg(0, in.beg);
  return std::make_tuple(StatusCode::SUCCESS, length);
}

datautil::StatusCode datautil::readBinaryFromFile(std::string filePath,
                                                  uint8_t* buffer,
                                                  size_t bufferSize) {
  if (nullptr == buffer) {
    QNN_ERROR("buffer is nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  std::ifstream in(filePath, std::ifstream::binary);
  if (!in) {
    QNN_ERROR("Failed to open input file: %s", filePath.c_str());
    return StatusCode::FILE_OPEN_FAIL;
  }
  if (!in.read(reinterpret_cast<char*>(buffer), bufferSize)) {
    QNN_ERROR("Failed to read the contents of: %s", filePath.c_str());
    return StatusCode::DATA_READ_FAIL;
  }
  return StatusCode::SUCCESS;
}

datautil::StatusCode datautil::writeDataToFile(std::string fileDir,
                                               std::string fileName,
                                               std::vector<size_t> dims,
                                               Qnn_DataType_t dataType,
                                               uint8_t* buffer) {
  if (nullptr == buffer) {
    QNN_ERROR("buffer is nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  if (!pal::Directory::makePath(fileDir)) {
    QNN_ERROR("Failed to create output directory: %s", fileDir.c_str());
    return StatusCode::DIRECTORY_CREATE_FAIL;
  }
  const std::string outputPath(fileDir + pal::Path::getSeparator() + fileName);
  std::ofstream os(outputPath, std::ofstream::binary);
  if (!os) {
    QNN_ERROR("Failed to open output file for writing: %s", outputPath.c_str());
    return StatusCode::FILE_OPEN_FAIL;
  }
  StatusCode err{StatusCode::SUCCESS};
  size_t length{0};
  std::tie(err, length) = datautil::calculateLength(dims, dataType);
  if (StatusCode::SUCCESS != err) {
    return err;
  }
  for (size_t l = 0; l < length; l++) {
    os.write(reinterpret_cast<char*>(&(*(buffer + l))), 1);
  }
  return StatusCode::SUCCESS;
}

datautil::StatusCode datautil::writeBatchDataToFile(std::vector<std::string> fileDirs,
                                                    std::string fileName,
                                                    std::vector<size_t> dims,
                                                    Qnn_DataType_t dataType,
                                                    uint8_t* buffer) {
  if (nullptr == buffer) {
    QNN_ERROR("buffer is nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  StatusCode err{StatusCode::SUCCESS};
  size_t length{0};
  std::tie(err, length) = datautil::calculateLength(dims, dataType);
  if (StatusCode::SUCCESS != err) {
    return err;
  }
  auto outputSize = (length);
  std::string fileDir = fileDirs[0];
    if (!pal::Directory::makePath(fileDir)) {
      QNN_INFO("Failed to create output directory: %s", fileDir.c_str());
      return StatusCode::DIRECTORY_CREATE_FAIL;
    }
    const std::string outputPath(fileDir + pal::Path::getSeparator() + fileName);
    std::ofstream os(outputPath, std::ofstream::binary);
    if (!os) {
      QNN_INFO("Failed to open output file for writing: %s", outputPath.c_str());
      return StatusCode::FILE_OPEN_FAIL;
    }
    for (size_t l = 0; l < outputSize; l++) {
      size_t bufferIndex = l + (0 * outputSize);
      os.write(reinterpret_cast<char*>(&(*(buffer + bufferIndex))), 1);
    }
  
  return StatusCode::SUCCESS;
}

datautil::StatusCode datautil::writeBinaryToFile(std::string fileDir,
                                                 std::string fileName,
                                                 uint8_t* buffer,
                                                 size_t bufferSize) {
  if (nullptr == buffer) {
    QNN_ERROR("buffer is nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  if (!pal::Directory::makePath(fileDir)) {
    QNN_ERROR("Failed to create output directory: %s", fileDir.c_str());
    return StatusCode::DIRECTORY_CREATE_FAIL;
  }
  const std::string outputPath(fileDir + pal::Path::getSeparator() + fileName);
  std::ofstream os(outputPath, std::ofstream::binary);
  if (!os) {
    QNN_ERROR("Failed to open output file for writing: %s", outputPath.c_str());
    return StatusCode::FILE_OPEN_FAIL;
  }
  os.write(reinterpret_cast<char*>(buffer), bufferSize);
  return StatusCode::SUCCESS;
}

template <typename T_QuantType>
datautil::StatusCode datautil::floatToTfN(
    T_QuantType* out, float* in, int32_t offset, float scale, size_t numElements) {
  static_assert(std::is_unsigned<T_QuantType>::value, "floatToTfN supports unsigned only!");

  if (nullptr == out || nullptr == in) {
    QNN_ERROR("Received a nullptr");
    return StatusCode::INVALID_BUFFER;
  }

  size_t dataTypeSizeInBytes = sizeof(T_QuantType);
  size_t bitWidth            = dataTypeSizeInBytes * g_bitsPerByte;
  double trueBitWidthMax     = pow(2, bitWidth) - 1;
  double encodingMin         = offset * scale;
  double encodingMax         = (trueBitWidthMax + offset) * scale;
  double encodingRange       = encodingMax - encodingMin;

  for (size_t i = 0; i < numElements; ++i) {
    int quantizedValue = round(trueBitWidthMax * (in[i] - encodingMin) / encodingRange);
    //QNN_INFO("Original value: %0.5f. Quantized value: %d", in[i], quantizedValue);
    if (quantizedValue < 0)
      quantizedValue = 0;
    else if (quantizedValue > (int)trueBitWidthMax)
      quantizedValue = (int)trueBitWidthMax;
    out[i] = static_cast<T_QuantType>(quantizedValue);
  }
  return StatusCode::SUCCESS;
}

template datautil::StatusCode datautil::floatToTfN<uint8_t>(
    uint8_t* out, float* in, int32_t offset, float scale, size_t numElements);

template datautil::StatusCode datautil::floatToTfN<uint16_t>(
    uint16_t* out, float* in, int32_t offset, float scale, size_t numElements);

template <typename T_QuantType>
datautil::StatusCode datautil::tfNToFloat(
    float* out, T_QuantType* in, int32_t offset, float scale, size_t numElements) {
  static_assert(std::is_unsigned<T_QuantType>::value, "tfNToFloat supports unsigned only!");

  if (nullptr == out || nullptr == in) {
    QNN_ERROR("Received a nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  for (size_t i = 0; i < numElements; i++) {
    double quantizedValue = static_cast<double>(in[i]);
    double offsetDouble   = static_cast<double>(offset);
    out[i]                = static_cast<double>((quantizedValue + offsetDouble) * scale);
  }
  return StatusCode::SUCCESS;
}

template datautil::StatusCode datautil::tfNToFloat<uint8_t>(
    float* out, uint8_t* in, int32_t offset, float scale, size_t numElements);

template datautil::StatusCode datautil::tfNToFloat<uint16_t>(
    float* out, uint16_t* in, int32_t offset, float scale, size_t numElements);

template <typename T_QuantType>
datautil::StatusCode datautil::castToFloat(float* out, T_QuantType* in, size_t numElements) {
  if (nullptr == out || nullptr == in) {
    QNN_ERROR("Received a nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  for (size_t i = 0; i < numElements; i++) {
    out[i] = static_cast<float>(in[i]);
  }
  return StatusCode::SUCCESS;
}

template datautil::StatusCode datautil::castToFloat<uint8_t>(float* out,
                                                             uint8_t* in,
                                                             size_t numElements);

template datautil::StatusCode datautil::castToFloat<uint16_t>(float* out,
                                                              uint16_t* in,
                                                              size_t numElements);

template datautil::StatusCode datautil::castToFloat<uint32_t>(float* out,
                                                              uint32_t* in,
                                                              size_t numElements);

template datautil::StatusCode datautil::castToFloat<int8_t>(float* out,
                                                            int8_t* in,
                                                            size_t numElements);

template datautil::StatusCode datautil::castToFloat<int16_t>(float* out,
                                                             int16_t* in,
                                                             size_t numElements);

template datautil::StatusCode datautil::castToFloat<int32_t>(float* out,
                                                             int32_t* in,
                                                             size_t numElements);

template <typename T_QuantType>
datautil::StatusCode datautil::castFromFloat(T_QuantType* out, float* in, size_t numElements) {
  if (nullptr == out || nullptr == in) {
    QNN_ERROR("Received a nullptr");
    return StatusCode::INVALID_BUFFER;
  }
  for (size_t i = 0; i < numElements; i++) {
    out[i] = static_cast<T_QuantType>(in[i]);
  }
  return StatusCode::SUCCESS;
}

template datautil::StatusCode datautil::castFromFloat<uint8_t>(uint8_t* out,
                                                               float* in,
                                                               size_t numElements);

template datautil::StatusCode datautil::castFromFloat<uint16_t>(uint16_t* out,
                                                                float* in,
                                                                size_t numElements);

template datautil::StatusCode datautil::castFromFloat<uint32_t>(uint32_t* out,
                                                                float* in,
                                                                size_t numElements);

template datautil::StatusCode datautil::castFromFloat<int8_t>(int8_t* out,
                                                              float* in,
                                                              size_t numElements);

template datautil::StatusCode datautil::castFromFloat<int16_t>(int16_t* out,
                                                               float* in,
                                                               size_t numElements);

template datautil::StatusCode datautil::castFromFloat<int32_t>(int32_t* out,
                                                               float* in,
                                                               size_t numElements);