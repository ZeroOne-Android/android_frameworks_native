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

#pragma once

namespace android::adpf::qti {

/*
 * What the QTI SurfaceFlinger extension tells the Qualcomm perf HAL on stock, for builds without
 * that extension: an early wakeup for the frame after the screen has been still, and a GPU floor
 * while frames are composed on the GPU. The calls only record what is wanted; a worker thread
 * talks to perfd (binder calls, and a dlopen of the perf client on first use), so nothing is
 * added to the commit and composite path. Without the perf client library nothing is sent.
 */

/** The screen is about to update after being still; called from PowerAdvisor. */
void requestEarlyWakeup();

/** Called once per composited frame, with whether any display composed it on the GPU. */
void onComposition(bool gpuComposited);

} // namespace android::adpf::qti
