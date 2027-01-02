# 함께 쓰는 소프트웨어

lsfg-vk를 바탕으로 쓴 두 파일을 빼면, 이 저장소에는 아래 소프트웨어의 소스나 실행 파일이 들어 있지 않습니다. 빌드할 때 쓰거나 배포 `zip`에 함께 담깁니다. 이 파일과 `LICENSE`(GPL-3.0-or-later), `LICENSE-EXCEPTION.md`(출처 표시 예외)는 배포 `zip`에도 함께 들어갑니다. 소스는 https://github.com/qoqoqi/android-frame-interpolation 에서 볼 수 있습니다.

| 소프트웨어 | 쓰는 곳 | 라이선스 |
|---|---|---|
| LLVM libc++ (Android NDK) | 앱의 `liblive.so`에 정적으로 연결 | Apache-2.0 WITH LLVM-exception |
| Android Debug Bridge (`adb.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`) | 배포 `zip`의 `adb` 폴더 | Apache-2.0 등, `zip`의 `adb/NOTICE.txt` 참고 |
| glslang | 셰이더를 빌드할 때 (컴파일된 SPIR-V는 앱에 포함) | 여러 허용 라이선스 |
| [lsfg-vk Android](https://github.com/GameNative/lsfg-vk-android) (`437208a`) | `tools/dropin/slots.py`(엔진 DLL의 번호와 연결)와 `tools/dropin/chain.py`(PC 시험 도구)의 바탕. 문구는 아래 | MIT |
| [FastRPC](https://github.com/quic/fastrpc) (Qualcomm) | `npu/dsp.hpp`와 `npu/dsp/skel.c`가 NPU를 부르는 방법을 여기서 읽고 새로 짠 것. 코드와 퀄컴 라이브러리는 들어 있지 않음 | BSD-3-Clause |
| lightforge-hvx | 퀄컴 SDK 없이 NPU 프로그램을 빌드하고 부르는 방법의 참고. 코드는 들어 있지 않음 | MIT |
| [zig](https://ziglang.org) 0.17.1 | NPU 프로그램을 빌드할 때. 앱에는 없음 | MIT |
| BoringSSL (`spake25519.c`의 설명과 상수) | `app/src/Spake2.java`가 같은 방식으로 새로 짠 것. 코드는 들어 있지 않음 | ISC |
| BoringSSL, adb (Ubuntu의 `android-libboringssl-dev`, `adb` 패키지) | `tools/pair_interop`의 시험에서만. 앱과 배포 `zip`에는 없음 | Apache-2.0 등 |

Android와 Retroid Pocket 등 제품 이름은 각 소유자의 상표이며, 이 프로젝트는 해당 회사와 관계가 없습니다.

## lsfg-vk Android (MIT)

> Copyright (c) 2025 lsfg-vk
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.
