@echo off
setlocal EnableExtensions EnableDelayedExpansion

rem Build and run PAGFullTest_<Backend> against the selected backend's baseline cache.
rem
rem Usage:
rem   autotest.bat [USE_OPENGL^|USE_OPENGL_SWIFTSHADER^|USE_D3D12^|USE_D3D12_WARP^|USE_VULKAN]
rem                [--clang-cl] [--filter ^<gtest filter^>]
rem
rem Run update_baseline.bat as a separate step first. It must not be called from here: it switches
rem git branches, and cmd.exe reads batch files from disk line by line, so the running script would
rem be corrupted or deleted mid-run. The same restriction applies to tgfx/autotest.bat.
rem
rem The script fails fast when the md5 cache for the selected backend is missing or does not match
rem test\baseline\version.json, because the tests would otherwise skip every pixel comparison.
rem Both Windows scripts build Release by default. The cache is keyed by backend only, so its
rem toolchain.txt records the compiler and build type; refresh it with update_baseline.bat using
rem the same compiler and build type.
rem

cd /d "%~dp0"
set "WORKSPACE=%CD%"
set "BACKEND="
set "USE_CLANG_CL=0"
set "FILTER_ARG="

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="--clang-cl" goto :arg_clang_cl
if /i "%~1"=="--filter" goto :arg_filter
if /i "%~1"=="-h" goto :usage
if /i "%~1"=="--help" goto :usage
if defined BACKEND goto :too_many_backends
set "BACKEND=%~1"
shift
goto :parse_args

:arg_clang_cl
set "USE_CLANG_CL=1"
shift
goto :parse_args

:arg_filter
if "%~2"=="" (
  echo Error: --filter requires a Google Test filter value. 1>&2
  exit /b 1
)
set "FILTER_ARG=--gtest_filter=%~2"
shift
shift
goto :parse_args

:too_many_backends
echo Error: specify only one backend. 1>&2
exit /b 1

:args_done
if not defined BACKEND set "BACKEND=USE_OPENGL"

call "win\tools\backend-args.bat" "%BACKEND%"
if not "%PAG_BACKEND_SUPPORTED%"=="1" exit /b 1
set "CMAKE_BACKEND_ARGS=%PAG_CMAKE_ARGS%"
set "BACKEND_NAME=%PAG_BACKEND_NAME%"
set "TARGET_SUFFIX=%PAG_TARGET_SUFFIX%"

:backend_ready
set "CACHE_DIR=%WORKSPACE%\test\baseline\.cache\%BACKEND_NAME%"
set "BUILD_DIR=%WORKSPACE%\build-autotest"
set "RESULT_DIR=%WORKSPACE%\result"
set "REFRESH_COMMAND=update_baseline.bat %BACKEND%"
if "%USE_CLANG_CL%"=="1" set "REFRESH_COMMAND=update_baseline.bat %BACKEND% --clang-cl"

where git >nul 2>nul
if errorlevel 1 (
  echo Error: git was not found.
  exit /b 1
)

rem Fail before building when the cache cannot drive pixel comparisons. A missing cache makes
rem Baseline::Compare() treat every key as a version change and skip the comparison silently.
if not exist "%CACHE_DIR%\md5.json" (
  echo Error: no baseline cache for '%BACKEND_NAME%'. Run "%REFRESH_COMMAND%" first.
  exit /b 1
)
git diff --no-index --quiet --ignore-cr-at-eol -- "%WORKSPACE%\test\baseline\version.json" "%CACHE_DIR%\version.json" >nul 2>nul
if errorlevel 1 (
  echo Error: the baseline cache for '%BACKEND_NAME%' is out of date. Run "%REFRESH_COMMAND%" first.
  exit /b 1
)
rem The md5 file does not encode the compiler or build type, so a matching marker is required.
rem Without it a cache from the other toolchain would silently drive this run.
if not exist "%CACHE_DIR%\toolchain.txt" (
  echo Error: the baseline cache for '%BACKEND_NAME%' has no toolchain marker. Run "%REFRESH_COMMAND%" first.
  exit /b 1
)
rem Configure MSVC, CMake, Ninja and the Windows SDK in this cmd process.
call "win\tools\vs-env.bat"
if errorlevel 1 (
  echo Error: failed to configure the Visual Studio C++ toolchain, CMake, Ninja or the Windows SDK.
  exit /b 1
)

set "CMAKE_COMPILER_ARGS=-DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl"
if "%USE_CLANG_CL%"=="1" (
  if defined VS_DIR if exist "%VS_DIR%\VC\Tools\Llvm\x64\bin" set "PATH=%VS_DIR%\VC\Tools\Llvm\x64\bin;%PATH%"
  where clang-cl >nul 2>nul
  if errorlevel 1 (
    echo Error: clang-cl was not found. Install the C++ Clang tools for Windows component.
    exit /b 1
  )
  python -c "import sys; sys.exit(0 if sys.version_info[0] == 3 else 1)" >nul 2>nul
  if not errorlevel 1 (
    set "CMAKE_COMPILER_ARGS=-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_C_COMPILER_LAUNCHER="python;%WORKSPACE%\win\tools\filter_clang.py" -DCMAKE_CXX_COMPILER_LAUNCHER="python;%WORKSPACE%\win\tools\filter_clang.py""
  ) else (
    py -3 -c "import sys; sys.exit(0 if sys.version_info[0] == 3 else 1)" >nul 2>nul
    if errorlevel 1 (
      echo Error: Python 3 through python or py -3 is required by the clang-cl compiler launcher. 1>&2
      exit /b 1
    )
    set "CMAKE_COMPILER_ARGS=-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_C_COMPILER_LAUNCHER="py;-3;%WORKSPACE%\win\tools\filter_clang.py" -DCMAKE_CXX_COMPILER_LAUNCHER="py;-3;%WORKSPACE%\win\tools\filter_clang.py""
  )
)

rem Detect the exact compiler version before trusting the cache, without configuring dependencies.
set "PROBE_DIR=%WORKSPACE%\build-autotest-toolchain"
if /i "%PROBE_DIR%"=="%BUILD_DIR%" (
  echo Error: the toolchain probe must not use the test build directory.
  exit /b 1
)
if exist "%PROBE_DIR%" rmdir /s /q "%PROBE_DIR%"
if exist "%PROBE_DIR%" (
  echo Error: cannot clear the toolchain probe directory.
  exit /b 1
)
cmake -G Ninja -S "%WORKSPACE%" -B "%PROBE_DIR%" %CMAKE_COMPILER_ARGS% -DPAG_TOOLCHAIN_ONLY=ON -DCMAKE_BUILD_TYPE=Release
set "PROBE_RESULT=%ERRORLEVEL%"
set "EXPECTED_TOOLCHAIN="
if "%PROBE_RESULT%"=="0" if exist "%PROBE_DIR%\baseline-toolchain-Release.txt" set /p EXPECTED_TOOLCHAIN=<"%PROBE_DIR%\baseline-toolchain-Release.txt"
if exist "%PROBE_DIR%" rmdir /s /q "%PROBE_DIR%"
if exist "%PROBE_DIR%" (
  echo Error: cannot remove the toolchain probe directory.
  exit /b 1
)
if not "%PROBE_RESULT%"=="0" (
  echo Error: CMake toolchain detection failed.
  exit /b 1
)
if not defined EXPECTED_TOOLCHAIN (
  echo Error: CMake did not produce a toolchain label.
  exit /b 1
)
set "CACHED_TOOLCHAIN="
set /p CACHED_TOOLCHAIN=<"%CACHE_DIR%\toolchain.txt"
if /i not "%CACHED_TOOLCHAIN%"=="%EXPECTED_TOOLCHAIN%" (
  echo Error: the baseline cache for '%BACKEND_NAME%' was built with "%CACHED_TOOLCHAIN%" but this run uses "%EXPECTED_TOOLCHAIN%". Run "%REFRESH_COMMAND%" first.
  exit /b 1
)

where node >nul 2>nul
if errorlevel 1 (
  echo Error: Node.js was not found.
  exit /b 1
)
where depsync >nul 2>nul
if not errorlevel 1 goto :depsync_ready
echo Installing depsync...
call npm install -g depsync@1.4.6
if errorlevel 1 (
  echo Error: installing depsync failed.
  exit /b 1
)
:depsync_ready
call depsync
if errorlevel 1 (
  echo Error: depsync failed.
  exit /b 1
)

if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"
echo Building PAGFullTest_%TARGET_SUFFIX% for '%BACKEND_NAME%'...
cmake -G Ninja -S "%WORKSPACE%" -B "%BUILD_DIR%" %CMAKE_BACKEND_ARGS% %CMAKE_COMPILER_ARGS% -DPAG_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
  echo Error: CMake configuration failed.
  exit /b 1
)
cmake --build "%BUILD_DIR%" --target PAGFullTest_%TARGET_SUFFIX% --parallel
if errorlevel 1 (
  echo Error: building PAGFullTest_%TARGET_SUFFIX% failed.
  exit /b 1
)

if exist "%RESULT_DIR%" rmdir /s /q "%RESULT_DIR%"
mkdir "%RESULT_DIR%"
pushd "%BUILD_DIR%"
set "TEST_FILTER_ARGS="
if defined FILTER_ARG set TEST_FILTER_ARGS="%FILTER_ARG%"
if defined PAG_TEST_DIAGNOSTIC_DIR (
  python "%WORKSPACE%\win\tools\diagnose_test.py" --dump-dir "%PAG_TEST_DIAGNOSTIC_DIR%" "%BUILD_DIR%\PAGFullTest_%TARGET_SUFFIX%.exe" --gtest_output=json:PAGFullTest.json %TEST_FILTER_ARGS%
) else (
  PAGFullTest_%TARGET_SUFFIX%.exe --gtest_output=json:PAGFullTest.json %TEST_FILTER_ARGS%
)
set "TEST_RESULT=%errorlevel%"
copy /y *.json "%RESULT_DIR%\" >nul 2>nul
popd
if exist "%WORKSPACE%\test\out" xcopy "%WORKSPACE%\test\out" "%RESULT_DIR%\out\" /E /I /Y /Q >nul

if not "%TEST_RESULT%"=="0" (
  echo PAGFullTest_%TARGET_SUFFIX% [%BACKEND_NAME%] failed.
  exit /b %TEST_RESULT%
)
echo PAGFullTest_%TARGET_SUFFIX% [%BACKEND_NAME%] passed.
exit /b 0

:usage
echo Usage: autotest.bat [USE_OPENGL^|USE_OPENGL_SWIFTSHADER^|USE_D3D12^|USE_D3D12_WARP^|USE_VULKAN] [--clang-cl] [--filter ^<gtest filter^>]
echo.
echo   USE_OPENGL             OpenGL (default backend).
echo   USE_OPENGL_SWIFTSHADER OpenGL on SwiftShader.
echo   USE_D3D12              D3D12 with hardware adapters.
echo   USE_D3D12_WARP         D3D12 forced onto WARP.
echo   USE_VULKAN             Reserved for the Vulkan backend.
echo.
echo   --clang-cl             Build with clang-cl so private-access tests are compiled in.
echo   --filter ^<expr^>         Forward a Google Test filter to the test binary.
echo.
echo Run update_baseline.bat as a separate step first; this script never checks out another commit.
echo Results are written to result\ (JSON report and failing screenshots).
exit /b 0
