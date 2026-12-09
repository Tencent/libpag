#
#  Tencent is pleased to support the open source community by making libpag available.
#
#  Copyright (C) 2026 Tencent. All rights reserved.
#
#  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
#  except in compliance with the License. You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
#  unless required by applicable law or agreed to in writing, software distributed under the
#  license is distributed on an "as is" basis, without warranties or conditions of any kind,
#  either express or implied. see the license for the specific language governing permissions
#  and limitations under the license.
#

Pod::Spec.new do |s|
  s.name = 'PAGXSwiftUI'
  s.version = '4.1.0'
  s.summary = 'SwiftUI components for PAGX islands.'
  s.description = 'Displays PAGX islands in SwiftUI, with typed ViewModel values, hotspots, slots '                   'and host themes. The pod brings in libpag of the same version.'
  s.homepage = 'https://github.com/Tencent/libpag'
  s.license = { :type => 'Apache-2.0', :file => '../../LICENSE.txt' }
  s.author = { 'Tencent' => 'https://github.com/Tencent/libpag' }
  s.source = { :git => 'https://github.com/Tencent/libpag.git', :tag => "v#{s.version}" }

  s.ios.deployment_target = '13.0'
  s.swift_versions = ['5.9']

  s.source_files = 'Sources/PAGXSwiftUI/**/*.swift'
  s.dependency 'libpag', "#{s.version}"
end
