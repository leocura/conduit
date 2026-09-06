/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include <jni.h>
#include <stdlib.h>

#include <opus.h>

/*
 * A thin binding, deliberately. The reason this project carries libopus rather than using
 * MediaCodec is that a lost packet has to be concealable and an FEC copy recoverable, and neither
 * is expressible through MediaCodec's interface. Both are just arguments to opus_decode here, so
 * the binding exposes them and lets the Kotlin side decide when to use them.
 */

JNIEXPORT jlong JNICALL
Java_org_kde_kdeconnect_plugins_audiostream_OpusDecoder_nativeCreate(JNIEnv *env, jclass clazz, jint sampleRate, jint channels)
{
    (void) env;
    (void) clazz;

    int error = OPUS_OK;
    OpusDecoder *decoder = opus_decoder_create(sampleRate, channels, &error);
    if (error != OPUS_OK) {
        return 0;
    }
    return (jlong) (intptr_t) decoder;
}

JNIEXPORT void JNICALL
Java_org_kde_kdeconnect_plugins_audiostream_OpusDecoder_nativeDestroy(JNIEnv *env, jclass clazz, jlong handle)
{
    (void) env;
    (void) clazz;

    if (handle != 0) {
        opus_decoder_destroy((OpusDecoder *) (intptr_t) handle);
    }
}

/*
 * Returns samples decoded per channel, or a negative Opus error code. A null `input` is a lost
 * packet, which is how concealment is asked for; `fec` asks for the previous frame to be recovered
 * out of this one.
 */
JNIEXPORT jint JNICALL
Java_org_kde_kdeconnect_plugins_audiostream_OpusDecoder_nativeDecode(JNIEnv *env,
                                                                    jclass clazz,
                                                                    jlong handle,
                                                                    jbyteArray input,
                                                                    jint inputOffset,
                                                                    jint inputSize,
                                                                    jshortArray output,
                                                                    jint frameSize,
                                                                    jboolean fec)
{
    (void) clazz;

    if (handle == 0) {
        return OPUS_INVALID_STATE;
    }
    OpusDecoder *decoder = (OpusDecoder *) (intptr_t) handle;

    jshort *pcm = (*env)->GetPrimitiveArrayCritical(env, output, NULL);
    if (pcm == NULL) {
        return OPUS_ALLOC_FAIL;
    }

    jbyte *data = NULL;
    if (input != NULL) {
        data = (*env)->GetPrimitiveArrayCritical(env, input, NULL);
        if (data == NULL) {
            (*env)->ReleasePrimitiveArrayCritical(env, output, pcm, 0);
            return OPUS_ALLOC_FAIL;
        }
    }

    int decoded = opus_decode(decoder,
                              data == NULL ? NULL : (const unsigned char *) (data + inputOffset),
                              data == NULL ? 0 : inputSize,
                              pcm,
                              frameSize,
                              fec ? 1 : 0);

    if (data != NULL) {
        (*env)->ReleasePrimitiveArrayCritical(env, input, data, JNI_ABORT);
    }
    (*env)->ReleasePrimitiveArrayCritical(env, output, pcm, 0);

    return decoded;
}
