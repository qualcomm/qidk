//============================================================================
// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause-Clear
//============================================================================

#include <jni.h>
#include "AndroidLogger.hpp"
#include <cstdlib>
#include <vector>
#include <string>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include "QnnSpeechToImage.hpp"
#include "SpeechToImage.hpp"
#include <fstream>
#include <filesystem>

std::string jstring_to_stdstring(JNIEnv* env, jstring str);
std::vector<int32_t> jlongArray_to_vector(JNIEnv* env, jlongArray jArray);


extern "C" {
  JNIEXPORT jint JNICALL
  Java_com_qualcomm_qti_speech_1to_1image_SpeechToImageNativeJNI_initializeApp(JNIEnv *env, jobject thiz, jstring cacheDir) {
    std::string cacheDirStr = jstring_to_stdstring(env, cacheDir) + "/";

    redirect_cout_cerr_to_logcat();

    return initialize(cacheDirStr);
  }

  JNIEXPORT void JNICALL
  Java_com_qualcomm_qti_speech_1to_1image_SpeechToImageNativeJNI_runStableDiffusion(JNIEnv *env, jobject thiz, jlongArray cond_tokens, jstring file_name) {
    stop_stable_diffusion = false;
    run_stable_diffusion(jlongArray_to_vector(env, cond_tokens), jstring_to_stdstring(env, file_name));
  }

  JNIEXPORT jint JNICALL
  Java_com_qualcomm_qti_speech_1to_1image_SpeechToImageNativeJNI_freeApp(JNIEnv *env, jobject thiz) {
    return free_app();
  }


  JNIEXPORT jstring JNICALL
  Java_com_qualcomm_qti_speech_1to_1image_SpeechToImageNativeJNI_runWhisper(JNIEnv *env, jobject thiz,
                                                                            jstring audio_path) {
    return (*env).NewStringUTF(run_whisper(jstring_to_stdstring(env, audio_path)).c_str());
  }

  JNIEXPORT void JNICALL
  Java_com_qualcomm_qti_speech_1to_1image_SpeechToImageNativeJNI_stopStableDiffusion(JNIEnv *env, jobject thiz) {
    stop_stable_diffusion = true;
  }
}

std::vector<int32_t> jlongArray_to_vector(JNIEnv* env, jlongArray jArray) {
  jsize length = env->GetArrayLength(jArray);

  jlong* elements = env->GetLongArrayElements(jArray, nullptr);

  std::vector<int32_t> result;
  result.reserve(length);

  for (jsize i = 0; i < length; ++i) {
    result.push_back(static_cast<int32_t>(elements[i]));
  }

  env->ReleaseLongArrayElements(jArray, elements, 0);

  return result;
}

std::string jstring_to_stdstring(JNIEnv* env, jstring str){
  const char *cstr = env->GetStringUTFChars(str, NULL);
  env->ReleaseStringUTFChars(str, cstr);
  return std::string(cstr);
}


