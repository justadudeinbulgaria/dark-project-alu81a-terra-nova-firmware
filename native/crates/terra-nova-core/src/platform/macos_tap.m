// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Thin native macOS bridge for Terra Nova:
 *  - Zero-subprocess CoreAudio default output volume & mute reader
 *  - Zero-subprocess NSWorkspace frontmost app reader
 *  - Native macOS 14.2+ CoreAudio Process Tap (AudioHardwareCreateProcessTap)
 *    for desktop audio capture without any virtual audio driver.
 */

#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreAudio/CATapDescription.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <AudioToolbox/AudioToolbox.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef void (*tn_audio_cb_t)(const float *samples, uint32_t count, uint32_t sample_rate, void *ctx);

bool tn_macos_get_volume(uint8_t *out_pct, bool *out_muted) {
    if (!out_pct || !out_muted) {
        return false;
    }
    AudioDeviceID dev = kAudioObjectUnknown;
    UInt32 size = sizeof(dev);
    AudioObjectPropertyAddress devAddr = {
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devAddr, 0, NULL, &size, &dev) != noErr ||
        dev == kAudioObjectUnknown) {
        return false;
    }

    Float32 vol = 0.0f;
    UInt32 volSize = sizeof(vol);
    AudioObjectPropertyAddress volAddr = {
        kAudioHardwareServiceDeviceProperty_VirtualMainVolume,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(dev, &volAddr, 0, NULL, &volSize, &vol) != noErr) {
        AudioObjectPropertyAddress scalarAddr = {
            kAudioDevicePropertyVolumeScalar,
            kAudioDevicePropertyScopeOutput,
            1
        };
        if (AudioObjectGetPropertyData(dev, &scalarAddr, 0, NULL, &volSize, &vol) != noErr) {
            return false;
        }
    }
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    *out_pct = (uint8_t)(vol * 100.0f + 0.5f);

    UInt32 muted = 0;
    UInt32 muteSize = sizeof(muted);
    AudioObjectPropertyAddress muteAddr = {
        kAudioDevicePropertyMute,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(dev, &muteAddr, 0, NULL, &muteSize, &muted) == noErr) {
        *out_muted = (muted != 0);
    } else {
        *out_muted = (*out_pct == 0);
    }
    return true;
}

bool tn_macos_get_frontmost_app(char *buf, size_t len) {
    if (!buf || len < 2) {
        return false;
    }
    @autoreleasepool {
        NSRunningApplication *app = [[NSWorkspace sharedWorkspace] frontmostApplication];
        NSString *name = app.localizedName;
        if (!name || name.length == 0) {
            return false;
        }
        const char *utf8 = [name UTF8String];
        if (!utf8) {
            return false;
        }
        strncpy(buf, utf8, len - 1);
        buf[len - 1] = '\0';
        return true;
    }
}

typedef struct {
    AudioObjectID       tap_id;
    AudioDeviceID       agg_id;
    AudioDeviceIOProcID io_proc;
    uint32_t            sample_rate;
    tn_audio_cb_t       cb;
    void               *ctx;
    dispatch_queue_t    queue;
    _Atomic bool        stopped;
} tn_macos_tap_t;

void *tn_macos_tap_start(tn_audio_cb_t cb, void *ctx, char *err_buf, size_t err_len) {
    if (!cb) {
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "null callback");
        return NULL;
    }
    if (@available(macOS 14.2, *)) {
        @autoreleasepool {
            CATapDescription *desc = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:@[]];
            desc.name = @"TerraNovaSystemAudioTap";
            desc.muteBehavior = CATapUnmuted;
            desc.privateTap = YES;

            AudioObjectID tap_id = kAudioObjectUnknown;
            OSStatus st = AudioHardwareCreateProcessTap(desc, &tap_id);
            if (st != noErr || tap_id == kAudioObjectUnknown) {
                if (err_buf && err_len > 0) {
                    snprintf(err_buf, err_len,
                             "CoreAudio Process Tap failed (OSStatus %d) — grant System Audio Recording in System Settings -> Privacy & Security",
                             (int)st);
                }
                return NULL;
            }

            CFStringRef tap_uid_cf = NULL;
            UInt32 uid_size = sizeof(tap_uid_cf);
            AudioObjectPropertyAddress uid_addr = {
                kAudioTapPropertyUID,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            st = AudioObjectGetPropertyData(tap_id, &uid_addr, 0, NULL, &uid_size, &tap_uid_cf);
            if (st != noErr || !tap_uid_cf) {
                AudioHardwareDestroyProcessTap(tap_id);
                if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Failed to read tap UID (%d)", (int)st);
                return NULL;
            }
            NSString *tap_uid = (__bridge_transfer NSString *)tap_uid_cf;
            NSString *agg_uid = [NSString stringWithFormat:@"io.terranova.tap.%@", [[NSUUID UUID] UUIDString]];

            NSDictionary *sub_tap = @{
                @(kAudioSubTapUIDKey): tap_uid,
                @(kAudioSubTapDriftCompensationKey): @YES,
            };
            NSDictionary *agg_dict = @{
                @(kAudioAggregateDeviceNameKey): @"TerraNovaTapDevice",
                @(kAudioAggregateDeviceUIDKey): agg_uid,
                @(kAudioAggregateDeviceIsPrivateKey): @YES,
                @(kAudioAggregateDeviceIsStackedKey): @NO,
                @(kAudioAggregateDeviceTapAutoStartKey): @YES,
                @(kAudioAggregateDeviceTapListKey): @[sub_tap],
            };

            AudioDeviceID agg_id = kAudioObjectUnknown;
            st = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)agg_dict, &agg_id);
            if (st != noErr || agg_id == kAudioObjectUnknown) {
                AudioHardwareDestroyProcessTap(tap_id);
                if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Failed to create aggregate tap device (%d)", (int)st);
                return NULL;
            }

            Float64 sr = 48000.0;
            UInt32 sr_size = sizeof(sr);
            AudioObjectPropertyAddress sr_addr = {
                kAudioDevicePropertyNominalSampleRate,
                kAudioObjectPropertyScopeGlobal,
                kAudioObjectPropertyElementMain
            };
            AudioObjectGetPropertyData(agg_id, &sr_addr, 0, NULL, &sr_size, &sr);

            tn_macos_tap_t *h = (tn_macos_tap_t *)calloc(1, sizeof(tn_macos_tap_t));
            h->tap_id = tap_id;
            h->agg_id = agg_id;
            h->sample_rate = (uint32_t)(sr > 8000.0 ? sr : 48000.0);
            h->cb = cb;
            h->ctx = ctx;
            atomic_init(&h->stopped, false);
            h->queue = dispatch_queue_create("io.terranova.audiotap", DISPATCH_QUEUE_SERIAL);

            st = AudioDeviceCreateIOProcIDWithBlock(&h->io_proc, agg_id, h->queue,
                ^(const AudioTimeStamp *inNow,
                  const AudioBufferList *inInputData,
                  const AudioTimeStamp *inInputTime,
                  AudioBufferList *outOutputData,
                  const AudioTimeStamp *inOutputTime) {
                    (void)inNow; (void)inInputTime; (void)outOutputData; (void)inOutputTime;
                    if (atomic_load(&h->stopped)) return;
                    if (!inInputData || inInputData->mNumberBuffers == 0) return;
                    const AudioBuffer *buf0 = &inInputData->mBuffers[0];
                    if (!buf0->mData || buf0->mDataByteSize < sizeof(float)) return;
                    uint32_t ch = buf0->mNumberChannels > 0 ? buf0->mNumberChannels : 1;
                    uint32_t frames = buf0->mDataByteSize / (sizeof(float) * ch);
                    if (frames == 0) return;
                    if (frames > 2048) frames = 2048;
                    float mono[2048];
                    const float *src = (const float *)buf0->mData;
                    if (ch == 1) {
                        memcpy(mono, src, frames * sizeof(float));
                    } else {
                        for (uint32_t i = 0; i < frames; i++) {
                            float acc = 0.0f;
                            for (uint32_t c = 0; c < ch; c++) {
                                acc += src[i * ch + c];
                            }
                            mono[i] = acc / (float)ch;
                        }
                    }
                    h->cb(mono, frames, h->sample_rate, h->ctx);
                });

            if (st != noErr) {
                AudioHardwareDestroyAggregateDevice(agg_id);
                AudioHardwareDestroyProcessTap(tap_id);
                h->queue = nil;
                free(h);
                if (err_buf && err_len > 0) snprintf(err_buf, err_len, "AudioDeviceCreateIOProcIDWithBlock failed (%d)", (int)st);
                return NULL;
            }

            st = AudioDeviceStart(agg_id, h->io_proc);
            if (st != noErr) {
                AudioDeviceDestroyIOProcID(agg_id, h->io_proc);
                AudioHardwareDestroyAggregateDevice(agg_id);
                AudioHardwareDestroyProcessTap(tap_id);
                h->queue = nil;
                free(h);
                if (err_buf && err_len > 0) snprintf(err_buf, err_len, "AudioDeviceStart failed (%d)", (int)st);
                return NULL;
            }
            return (void *)h;
        }
    } else {
        if (err_buf && err_len > 0) {
            snprintf(err_buf, err_len, "CoreAudio Process Taps require macOS 14.2+; select a BlackHole or microphone input instead");
        }
        return NULL;
    }
}

void tn_macos_tap_stop(void *handle) {
    if (!handle) return;
    tn_macos_tap_t *h = (tn_macos_tap_t *)handle;
    atomic_store(&h->stopped, true);
    if (h->io_proc) {
        AudioDeviceStop(h->agg_id, h->io_proc);
        AudioDeviceDestroyIOProcID(h->agg_id, h->io_proc);
    }
    if (h->queue) {
        /* Drain any in-flight/queued IOProc block before freeing h or Rust ctx_ptr */
        dispatch_sync(h->queue, ^{});
    }
    if (h->agg_id != kAudioObjectUnknown) {
        AudioHardwareDestroyAggregateDevice(h->agg_id);
    }
    if (@available(macOS 14.2, *)) {
        if (h->tap_id != kAudioObjectUnknown) {
            AudioHardwareDestroyProcessTap(h->tap_id);
        }
    }
    h->queue = nil;
    free(h);
}

void tn_macos_daemon_app_init(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [app finishLaunching];
    }
}

void tn_macos_daemon_pump(double timeout_sec) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        NSDate *until = [NSDate dateWithTimeIntervalSinceNow:timeout_sec];
        NSEvent *ev = [app nextEventMatchingMask:NSEventMaskAny
                                       untilDate:until
                                          inMode:NSDefaultRunLoopMode
                                         dequeue:YES];
        if (ev) {
            [app sendEvent:ev];
            [app updateWindows];
        }
    }
}
