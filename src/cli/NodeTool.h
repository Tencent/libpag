/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <string>
#include <vector>

namespace pagx::cli {

std::string CurrentExecutablePath();
std::string NodeExecutablePath();
// Explicit override, bundled runtime next to the executable, then repository checkout.
std::string ResolveHTMLTool(const char* environment, const char* bundledEntry,
                            const char* sourceEntry);
// Without output, inherit stdio and replace the POSIX process to preserve signals and exit codes.
// With output, drain stdout as a document payload and leave stderr attached for diagnostics.
int RunNodeTool(const std::string& script, const std::vector<std::string>& arguments,
                std::string* output = nullptr);

}  // namespace pagx::cli
