# 함께 쓰는 소프트웨어

이 저장소에는 아래 소프트웨어의 소스나 실행 파일이 들어 있지 않습니다. 빌드할 때 쓰거나 배포 `zip`에 함께 담깁니다.

| 소프트웨어 | 쓰는 곳 | 라이선스 |
|---|---|---|
| LLVM libc++ (Android NDK) | 앱의 `liblive.so`에 정적으로 연결 | Apache-2.0 WITH LLVM-exception |
| Android Debug Bridge (`adb.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`) | 배포 `zip`의 `adb` 폴더 | Apache-2.0 등, `zip`의 `adb/NOTICE.txt` 참고 |
| glslang | 셰이더를 빌드할 때 | 여러 허용 라이선스, 결과물에는 포함되지 않음 |

Android와 Retroid Pocket 등 제품 이름은 각 소유자의 상표이며, 이 프로젝트는 해당 회사와 관계가 없습니다.
