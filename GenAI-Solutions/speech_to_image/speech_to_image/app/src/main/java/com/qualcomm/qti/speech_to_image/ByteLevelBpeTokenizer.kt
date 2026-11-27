//============================================================================
// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause-Clear
//============================================================================

package com.qualcomm.qti.speech_to_image

import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileReader
import java.io.Reader
import java.text.Normalizer
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

/**
 * Minimal Hugging Face byte-level BPE implementation for the bundled CLIP and Whisper tokenizers.
 *
 * This intentionally implements only the tokenizer features used by tokenizer.json and
 * detokenizer.json in this application.
 */
internal class ByteLevelBpeTokenizer private constructor(
    private val tokenToId: Map<String, Int>,
    private val idToToken: Map<Int, String>,
    private val mergeRanks: Map<TokenPair, Int>,
    private val specialTokenIds: Set<Int>,
    private val unknownTokenId: Int?,
    private val endOfWordSuffix: String,
) {
    private val bpeCache = ConcurrentHashMap<String, List<String>>()

    fun encodeClip(text: String): IntArray {
        val result = ArrayList<Int>()
        result.add(requireNotNull(tokenToId[CLIP_BOS_TOKEN]) { "Missing CLIP BOS token" })

        val normalizedText = Normalizer.normalize(text, Normalizer.Form.NFC)
            .replace(WHITESPACE_PATTERN, " ")
            .lowercase(Locale.ROOT)

        for (match in CLIP_TOKEN_PATTERN.findAll(normalizedText)) {
            val byteEncodedToken = encodeBytes(match.value)
            for (piece in applyBpe(byteEncodedToken)) {
                val tokenId = tokenToId[piece] ?: unknownTokenId
                requireNotNull(tokenId) { "Token '$piece' is missing from the vocabulary" }
                result.add(tokenId)
            }
        }

        result.add(requireNotNull(tokenToId[CLIP_EOS_TOKEN]) { "Missing CLIP EOS token" })
        return result.toIntArray()
    }

    fun decode(ids: IntArray, skipSpecialTokens: Boolean = true): String {
        val byteLevelText = buildString {
            for (id in ids) {
                if (skipSpecialTokens && id in specialTokenIds) {
                    continue
                }
                idToToken[id]?.let(::append)
            }
        }

        val output = ByteArrayOutputStream(byteLevelText.length)
        for (character in byteLevelText) {
            val value = UNICODE_TO_BYTE[character]
            if (value == null) {
                output.write(character.toString().toByteArray(Charsets.UTF_8))
            } else {
                output.write(value)
            }
        }
        return output.toByteArray().toString(Charsets.UTF_8)
    }

    private fun encodeBytes(value: String): String = buildString {
        for (byte in value.toByteArray(Charsets.UTF_8)) {
            append(BYTE_TO_UNICODE[byte.toInt() and 0xff])
        }
    }

    private fun applyBpe(token: String): List<String> = bpeCache.getOrPut(token) {
        if (token.isEmpty()) {
            return@getOrPut emptyList()
        }

        val word = token.map(Char::toString).toMutableList()
        if (endOfWordSuffix.isNotEmpty()) {
            word[word.lastIndex] += endOfWordSuffix
        }

        while (word.size > 1) {
            var bestPair: TokenPair? = null
            var bestRank = Int.MAX_VALUE

            for (index in 0 until word.lastIndex) {
                val pair = TokenPair(word[index], word[index + 1])
                val rank = mergeRanks[pair] ?: continue
                if (rank < bestRank) {
                    bestPair = pair
                    bestRank = rank
                }
            }

            val pairToMerge = bestPair ?: break
            val mergedWord = ArrayList<String>(word.size)
            var index = 0
            while (index < word.size) {
                if (
                    index < word.lastIndex &&
                    word[index] == pairToMerge.first &&
                    word[index + 1] == pairToMerge.second
                ) {
                    mergedWord.add(pairToMerge.first + pairToMerge.second)
                    index += 2
                } else {
                    mergedWord.add(word[index])
                    index++
                }
            }
            word.clear()
            word.addAll(mergedWord)
        }

        word.toList()
    }

    companion object {
        private const val CLIP_BOS_TOKEN = "<|startoftext|>"
        private const val CLIP_EOS_TOKEN = "<|endoftext|>"

        private val WHITESPACE_PATTERN = Regex("""\s+""")
        private val CLIP_TOKEN_PATTERN = Regex(
            """<\|startoftext\|>|<\|endoftext\|>|'s|'t|'re|'ve|'m|'ll|'d|[\p{L}]+|[\p{N}]|[^\s\p{L}\p{N}]+""",
        )

        private val BYTE_TO_UNICODE: CharArray = createByteToUnicodeMap()
        private val UNICODE_TO_BYTE: Map<Char, Int> = buildMap {
            BYTE_TO_UNICODE.forEachIndexed { byte, character -> put(character, byte) }
        }

        fun fromFile(path: String): ByteLevelBpeTokenizer {
            return FileReader(File(path)).use(::fromReader)
        }

        private fun fromReader(reader: Reader): ByteLevelBpeTokenizer {
            val root = JSONObject(reader.readText())
            val model = root.getJSONObject("model")
            val vocabularyJson = model.getJSONObject("vocab")
            val tokenToId = HashMap<String, Int>(vocabularyJson.length())
            val idToToken = HashMap<Int, String>(vocabularyJson.length())
            for (token in vocabularyJson.keys()) {
                val id = vocabularyJson.getInt(token)
                tokenToId[token] = id
                idToToken[id] = token
            }

            val mergesJson = model.getJSONArray("merges")
            val mergeRanks = HashMap<TokenPair, Int>(mergesJson.length())
            for (rank in 0 until mergesJson.length()) {
                val merge = mergesJson.getString(rank)
                val separator = merge.indexOf(' ')
                require(separator > 0) { "Invalid BPE merge '$merge'" }
                mergeRanks[TokenPair(merge.substring(0, separator), merge.substring(separator + 1))] = rank
            }

            val specialTokenIds = HashSet<Int>()
            val addedTokens = root.optJSONArray("added_tokens")
            if (addedTokens != null) {
                for (index in 0 until addedTokens.length()) {
                    val addedToken = addedTokens.getJSONObject(index)
                    if (addedToken.optBoolean("special", false)) {
                        specialTokenIds.add(addedToken.getInt("id"))
                    }
                }
            }

            val unknownToken = model.optString("unk_token").takeUnless {
                it.isEmpty() || it == "null"
            }

            return ByteLevelBpeTokenizer(
                tokenToId = tokenToId,
                idToToken = idToToken,
                mergeRanks = mergeRanks,
                specialTokenIds = specialTokenIds,
                unknownTokenId = unknownToken?.let(tokenToId::get),
                endOfWordSuffix = model.optString("end_of_word_suffix").takeUnless {
                    it == "null"
                }.orEmpty(),
            )
        }

        private fun createByteToUnicodeMap(): CharArray {
            val directBytes = ArrayList<Int>()
            directBytes.addAll(33..126)
            directBytes.addAll(161..172)
            directBytes.addAll(174..255)

            val unicodeValues = directBytes.toMutableList()
            var extraCodePoint = 0
            for (byte in 0..255) {
                if (byte !in directBytes) {
                    directBytes.add(byte)
                    unicodeValues.add(256 + extraCodePoint)
                    extraCodePoint++
                }
            }

            val result = CharArray(256)
            for (index in directBytes.indices) {
                result[directBytes[index]] = unicodeValues[index].toChar()
            }
            return result
        }
    }

    private data class TokenPair(val first: String, val second: String)
}