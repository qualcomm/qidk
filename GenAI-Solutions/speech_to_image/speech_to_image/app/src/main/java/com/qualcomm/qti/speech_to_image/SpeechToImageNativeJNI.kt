//============================================================================
// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause-Clear
//============================================================================

package com.qualcomm.qti.speech_to_image

import android.util.Log

object SpeechToImageNativeJNI {
    init {
        System.loadLibrary("speech_to_image-native")
    }

    private const val MAX_TOKENS = 77
    private const val EOS_TOKEN = 49407L
    private const val PAD_TOKEN = 0L

    private lateinit var clipTokenizer: ByteLevelBpeTokenizer
    private lateinit var whisperTokenizer: ByteLevelBpeTokenizer

    fun initializeTokenizers(cacheDir: String) {
        clipTokenizer = ByteLevelBpeTokenizer.fromFile("$cacheDir/tokenizer.json")
        whisperTokenizer = ByteLevelBpeTokenizer.fromFile("$cacheDir/detokenizer.json")
    }

    fun generateImage(prompt: String, fileName: String) : Boolean {
        val startTime = System.nanoTime()

        if (!::clipTokenizer.isInitialized) {
            Log.e("StableDiff", "CLIP tokenizer is not initialized")
            return false
        }

        val tokensSplit = clipTokenizer.encodeClip(prompt).map(Int::toLong).toLongArray()
        // Match the SD 2.1 reference CLIPTokenizer (qai_hub_models v0.65.0):
        // [BOS, ...prompt..., EOS, PAD...] with PAD = 0 ("!"), truncated to 77 keeping EOS last.
        val tokens = LongArray(MAX_TOKENS) { PAD_TOKEN }
        if (tokensSplit.size > MAX_TOKENS) {
            tokensSplit.copyInto(tokens, 0, 0, MAX_TOKENS - 1)
            tokens[MAX_TOKENS - 1] = EOS_TOKEN
        } else {
            tokensSplit.copyInto(tokens)
        }

        runStableDiffusion(tokens, fileName)

        val endTime = System.nanoTime()
        val elapsedTime = (endTime - startTime) / 1_000_000
        Log.i("StableDiff", "Elapsed time: $elapsedTime ms")
        return true;
    }


    fun speechToText(audioPath: String): String {
        if (!::whisperTokenizer.isInitialized) {
            Log.e("StableDiff", "Whisper tokenizer is not initialized")
            return ""
        }

        val tokenIds = runWhisper(audioPath)
            .split(',')
            .mapNotNull { it.trim().toIntOrNull() }
            .toIntArray()
        return whisperTokenizer.decode(tokenIds)
    }

    external fun initializeApp(cacheDir: String) : Int
    private external fun runStableDiffusion(condTokens : LongArray, fileName: String)
    private external fun runWhisper(audioPath: String): String;
    external fun freeApp(): Int
    external fun stopStableDiffusion();
}