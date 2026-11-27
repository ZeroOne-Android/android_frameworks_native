/*
 * Copyright 2026 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#undef LOG_TAG
#define LOG_TAG "QtiPerfHints"

#define ATRACE_TAG ATRACE_TAG_GRAPHICS

#include "QtiPerfHints.h"

#include <dlfcn.h>
#include <pthread.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include <common/trace.h>
#include <utils/Log.h>
#include <utils/Timers.h>

namespace android::adpf::qti {
namespace {

// VENDOR_HINT_PICARD_GPU_DISP_EARLY_WAKEUP: its perfboostsconfig entry writes kgsl's touch_wake
// (kgsl only wakes the GPU out of slumber on touch input by itself) and requests the display early
// wakeup, for the entry's own timeout. perfd keeps an identical active hint once, so sending it
// more often than this only adds binder calls.
constexpr int kEarlyWakeupHint = 0x00001098;
constexpr nsecs_t kEarlyWakeupInterval = ms2ns(1000);

// GPU composition: stock's large composition hint (0x1097) holds the GPU at its top power level
// and the big clusters at 1.6 GHz for 5 s. Instead, while frames keep being composed on the GPU
// (blur, too many layers for the display hardware: any app, not only the launcher), hold the GPU
// floor that made the blurred shade's composition fit 120 Hz frames in traces (688 MHz, kgsl's
// thermal limit still caps it), with a short lock renewed while it lasts. A single GPU frame now
// and then does not start it.
constexpr int kGpuMinFreqResource = 0x4280C000; // MHz
constexpr int kGpuMinFreqMhz = 688;
constexpr int kGpuFramesToBoost = 3;
constexpr int kGpuLockMs = 500;
constexpr nsecs_t kGpuRenewInterval = ms2ns(kGpuLockMs / 2);

using PerfHintFn = int (*)(int hint, const char* pkg, int duration, int type);
using PerfLockAcqFn = int (*)(int handle, int duration, int list[], int numArgs);

class Worker {
public:
    static Worker& get() {
        // Never destroyed: the detached thread uses it until the process ends
        static Worker* instance = new Worker();
        return *instance;
    }

    void requestEarlyWakeup() {
        const nsecs_t now = systemTime();
        if (now - mLastEarlyWakeup.load() < kEarlyWakeupInterval) return;
        mLastEarlyWakeup = now;
        post([this] { mEarlyWakeupPending = true; });
    }

    // Main thread only
    void onComposition(bool gpuComposited) {
        if (!gpuComposited) {
            mGpuFrames = 0;
            return;
        }
        if (++mGpuFrames < kGpuFramesToBoost) return;
        const nsecs_t now = systemTime();
        if (now - mLastGpuLock < kGpuRenewInterval) return;
        mLastGpuLock = now;
        post([this] { mGpuLockPending = true; });
    }

private:
    Worker() {
        std::thread([this] { loop(); }).detach();
    }

    template <typename F>
    void post(F&& setPending) {
        {
            std::lock_guard lock(mMutex);
            setPending();
        }
        mCondition.notify_one();
    }

    void loop() {
        pthread_setname_np(pthread_self(), "QtiPerfHints");
        void* lib = dlopen("libqti-perfd-client_system.so", RTLD_NOW | RTLD_LOCAL);
        auto perfHint = lib ? reinterpret_cast<PerfHintFn>(dlsym(lib, "perf_hint")) : nullptr;
        auto perfLockAcq =
                lib ? reinterpret_cast<PerfLockAcqFn>(dlsym(lib, "perf_lock_acq")) : nullptr;
        if (!perfHint || !perfLockAcq) {
            ALOGI("No QTI perf client (%s), no perf hints", dlerror());
            return;
        }
        int gpuHandle = 0;
        while (true) {
            std::unique_lock lock(mMutex);
            mCondition.wait(lock, [this] { return mEarlyWakeupPending || mGpuLockPending; });
            const bool earlyWakeup = std::exchange(mEarlyWakeupPending, false);
            const bool gpuLock = std::exchange(mGpuLockPending, false);
            lock.unlock();

            if (earlyWakeup) {
                SFTRACE_NAME("QtiPerfHints::earlyWakeup");
                // A duration of -1 takes the timeout of the hint's perfboostsconfig entry
                perfHint(kEarlyWakeupHint, nullptr, -1, 0);
            }
            if (gpuLock) {
                SFTRACE_NAME("QtiPerfHints::gpuComposition");
                int resources[] = {kGpuMinFreqResource, kGpuMinFreqMhz};
                // Passing the last handle renews that lock instead of stacking a new one
                const int handle = perfLockAcq(gpuHandle, kGpuLockMs, resources, 2);
                gpuHandle = handle > 0 ? handle : 0;
            }
        }
    }

    std::atomic<nsecs_t> mLastEarlyWakeup = 0;
    int mGpuFrames = 0;
    nsecs_t mLastGpuLock = 0;

    std::mutex mMutex;
    std::condition_variable mCondition;
    bool mEarlyWakeupPending = false;
    bool mGpuLockPending = false;
};

} // namespace

void requestEarlyWakeup() {
    Worker::get().requestEarlyWakeup();
}

void onComposition(bool gpuComposited) {
    Worker::get().onComposition(gpuComposited);
}

} // namespace android::adpf::qti
