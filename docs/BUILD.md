# 직접 빌드하기

배포본은 Windows에서 빌드합니다. 앱은 리눅스(Ubuntu 24.04)에서도 빌드됩니다. 설치 도구는 Windows에서만 빌드됩니다.

## 리눅스와 클라우드
```bash
bash tools/build_linux.sh
```
필요한 도구를 `~/.cache/fg-tools`에 한 번 내려받고, 기기가 필요 없는 시험을 실행한 뒤 `out/app/fgcontrol.apk`를 만듭니다.

- `curl`, `unzip`, `g++`, JDK 17, Python 3(`numpy`, `Pillow`)이 있어야 합니다. (아래 시험만 돌릴 때는 JDK 11 이상이면 됩니다. 앱 빌드에는 17을 씁니다.)
- 다른 버전의 JDK가 기본이면 17을 PATH 앞에 두세요. 클라우드 환경에서는 `dl.google.com` 접속을 허용해야 합니다.
- Android SDK와 NDK를 내려받으므로 [이용약관](https://developer.android.com/studio/terms)에 동의하는 것이 됩니다.
- 앱은 임시 열쇠로 서명됩니다. **고친 코드가 빌드되는지 확인하는 용도**이고, 설치된 배포본 위에 업데이트할 수 없습니다.
- 화면에 실제로 나오는지와 속도는 기기에서만 확인할 수 있습니다.

아래는 Windows 기준입니다.

## 준비물
| 도구 | 쓴 버전 |
|---|---|
| Python, `numpy`, `Pillow` | 3.13 |
| JDK (`java`, `javac`, `keytool`이 PATH에 있어야 함) | 17 |
| Android SDK: `platforms/android-35`, `build-tools/35.0.0` | 35 |
| Android NDK | r27c |
| [glslang](https://github.com/KhronosGroup/glslang/releases) | 16.7 |
| Android SDK Platform-Tools (설치 도구에 담을 adb) | 배포에 쓴 버전을 릴리스 노트에 적어 두세요 |

설치 도구는 Windows에 들어 있는 .NET Framework 컴파일러로 빌드하므로 따로 받을 것이 없습니다.

NPU 보간까지 넣으려면 [zig](https://ziglang.org/download/) 0.17.1을 풀고 `FG_ZIG` 환경 변수에 그 실행 파일의 경로를 줍니다. 퀄컴 SDK는 필요 없습니다. 주지 않으면 NPU만 빠지고, 실험실의 스위치도 나오지 않습니다([NPU.md](NPU.md)).

## 빌드
저장소 폴더에서 차례로 실행합니다. `<...>`는 자신의 경로로 바꾸세요.

```powershell
# 1. 셰이더와 측정 프로그램
python motion/android/build.py <ndk> <glslang.exe> out/motion

# 2. 앱: out/app/fgcontrol.apk
python app/build.py <sdk> <ndk> <glslang.exe> out/motion/spv out/app <열쇠.jks> <비밀번호.txt>

# 3. 설치 도구, adb, 사용설명서: out/release
python app/build_pc.py out/app/fgcontrol.apk <platform-tools> out/release
```

2번은 서명 열쇠와 비밀번호 파일이 둘 다 없을 때만 새로 만듭니다. 한쪽만 있으면 덮어쓰지 않고 멈춥니다. **열쇠와 비밀번호는 저장소 밖에 두고 잃어버리지 마세요.** 다른 열쇠로 서명한 앱은 이미 설치된 앱 위에 업데이트할 수 없습니다. 배포본이 설치되어 있다면 먼저 지워야 합니다.

### 서명 열쇠 백업
열쇠(`.jks`)와 비밀번호 파일을 한 쌍으로 백업하세요. 둘 중 하나만 잃어버려도 기존 사용자는 업데이트할 수 없습니다.

- 저장소 밖에, 서로 다른 두 곳(예: 암호화된 외장 드라이브와 비밀번호 관리자 첨부)에 복사해 두세요.
- 비밀번호 파일은 소유자만 읽을 수 있게 만들어집니다. Windows에서는 파일 속성 → 보안에서 본인 계정만 남기세요.
- 백업이 실제로 열리는지 가끔 확인하세요. `keytool -list -keystore <열쇠.jks> -storepass:file <비밀번호.txt>`가 목록을 보여 주면 됩니다.
- 열쇠가 유출되면 같은 열쇠로 서명한 가짜 업데이트를 막을 방법이 없습니다. 그때는 새 열쇠로 다시 배포하고 사용자에게 재설치를 안내해야 합니다.

빌드 산출물의 zip 시각은 고정됩니다. `SOURCE_DATE_EPOCH` 환경 변수(초 단위)를 주면 그 시각을 씁니다. 도구 버전이 같으면 같은 소스에서 같은 APK가 나오는 것을 목표로 합니다.

앱 빌드는 `motion/mplan.py`와 `live/java/Plan.java`가 여러 화면 크기에서 같은 계획을 만드는지도 확인합니다.

## 시험
`live/*_test.cpp`는 간격 맞추기와 자동 조절의 판단을 확인하는 작은 프로그램입니다. `app/plans.py`는 `live/java/Plan.java`와 `motion/mplan.py`가 같은 계획을 만드는지 봅니다. 기기와 Android SDK 없이 한꺼번에 돌릴 수 있습니다.

```bash
bash tools/test.sh
```
`g++`, JDK 11 이상, Python 3(`numpy`, `Pillow`)이 있어야 합니다. GitHub도 푸시와 PR마다 같은 시험과 리눅스 APK 빌드(셰이더 컴파일·검증 포함)를 돌립니다(`.github/workflows/test.yml`).

셰이더가 만든 그림도 봅니다. 정답을 아는 합성 장면을 보간해 차이를 재고, 전에 잰 값보다 나빠지면 실패합니다. Vulkan이 되는 PC면 어디서든 돌릴 수 있고(`numpy`, `Pillow`, `vulkan`), GitHub에서는 CPU로 돕니다.
```
python tools/pixel_test.py out/motion/spv      # 움직임, 장면 전환, 멈춘 화면, 고정된 표시. 10초쯤
python tools/turn_test.py <glslang.exe> out/motion/spv    # 패널 방향으로 돌려 그린 그림. 30초쯤
```
기준값은 GitHub의 CPU에서 잰 것이고, 그래픽카드에서는 조금 더 낮게 나옵니다. 실패하면 새로 잰 값의 표가 로그에 찍힙니다. 그림을 일부러 바꿨다면 GitHub 로그의 표로 기준값을 바꾸고, 값이 커졌다면 PR에 까닭을 적어 주세요. 합성 장면이라 실제 게임의 화질이나 기기에서만 생기는 문제는 잡지 못합니다.

기기에서 돌리려면:

```powershell
<ndk>/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe --target=aarch64-linux-android33 -std=c++17 -O1 -static-libstdc++ live/pace_test.cpp -o out/pace_test
adb push out/pace_test /data/local/tmp/
adb shell "chmod 755 /data/local/tmp/pace_test; /data/local/tmp/pace_test; rm /data/local/tmp/pace_test"
```

## 측정 기록 보기
```powershell
adb shell setprop debug.fg.log 1
```
다음에 보간이 시작될 때부터 캡처 시각과 통계를 `/data/local/tmp/fg_control.log`에 남깁니다. 화면 내용은 남기지 않습니다. 끄려면 값을 `0`으로 바꿉니다.
