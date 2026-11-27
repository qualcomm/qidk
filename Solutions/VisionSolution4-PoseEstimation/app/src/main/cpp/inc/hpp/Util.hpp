//==============================================================================
//
//  Copyright (c) 2017-2019 Qualcomm Technologies, Inc.
//  All Rights Reserved.
//  Confidential and Proprietary - Qualcomm Technologies, Inc.
//
//==============================================================================

#ifndef UTIL_H
#define UTIL_H

#include <vector>
#include <string>
#include <sstream>

#include "DlSystem/ITensorFactory.hpp"
#include "DlSystem/TensorShape.hpp"

template <typename Container> Container& split(Container& result, const typename Container::value_type & s, typename Container::value_type::value_type delimiter )
{
  result.clear();
  std::istringstream ss( s );
  while (!ss.eof())
  {
    typename Container::value_type field;
    getline( ss, field, delimiter );
    if (field.empty()) continue;
    result.push_back( field );
  }
  return result;
}


struct PoseTransform {
  double center_x = 0.0;
  double center_y = 0.0;
  double scale_x = 0.0;
  double scale_y = 0.0;
};

cv::Mat get_affine_transform(int dst_w, int dst_h, int inv, const PoseTransform& transform);
void getcenterscale(int image_width, int image_height, PoseTransform& transform, float bottom, float left, float top, float right);
float** getCoords(std::vector<float32_t> buff, const PoseTransform& transform);

#endif

