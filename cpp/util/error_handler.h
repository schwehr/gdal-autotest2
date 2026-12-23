// Copyright 2014 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_ERROR_HANDLER_H_
#define THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_ERROR_HANDLER_H_

#include <algorithm>
#include <string>
#include <vector>

#include "third_party/gdal/port/cpl_error.h"
#include "third_party/gdal/port/cpl_port.h"

// Use gUnit LOG messages to emit GDAL log messages.
void CPLGoogleLogErrorHandler(CPLErr error_class,
                              int error_num,
                              const char *error_msg);

// Put an instance of this on the stack for noisy test cases.
class WithQuietHandler {
 public:
  WithQuietHandler() { CPLPushErrorHandler(CPLQuietErrorHandler); }
  ~WithQuietHandler() { CPLPopErrorHandler(); }
};

// Captures GDAL errors and warnings emitted while on the stack without logging.
class ScopedErrorCapturer {
 public:
  ScopedErrorCapturer() {
    CPLErrorReset();
    CPLPushErrorHandlerEx(&ScopedErrorCapturer::Callback, this);
  }
  ScopedErrorCapturer(const ScopedErrorCapturer&) = delete;
  ScopedErrorCapturer& operator=(const ScopedErrorCapturer&) = delete;
  ~ScopedErrorCapturer() {
    CPLPopErrorHandler();
    CPLErrorReset();
  }

  const std::vector<CPLErr>& types() const { return types_; }
  const std::vector<std::string>& messages() const { return messages_; }
  bool has_failure() const {
    return std::ranges::find(types_, CE_Failure) != types_.end();
  }
  bool has_warning() const {
    return std::ranges::find(types_, CE_Warning) != types_.end();
  }

 private:
  static void CPL_STDCALL Callback(CPLErr err_class, int /*err_num*/,
                                   const char* msg) {
    auto* self =
        static_cast<ScopedErrorCapturer*>(CPLGetErrorHandlerUserData());
    if (self == nullptr) return;
    self->types_.push_back(err_class);
    self->messages_.emplace_back(msg ? msg : "");
  }

  std::vector<CPLErr> types_;
  std::vector<std::string> messages_;
};

#endif  // THIRD_PARTY_GDAL_AUTOTEST2_CPP_UTIL_ERROR_HANDLER_H_
