# 옵션과 시험용 스위치

앱의 화질 옵션과 서로 겹치는 규칙은 [`live/engine.txt`](../live/engine.txt)에, 그 뜻은 [`live/java/Options.java`](../live/java/Options.java)에 있습니다. 둘 다 엔진의 일부라서 앱은 목록을 그리고 고른 값을 넘기기만 합니다([ENGINE_PACK.md](ENGINE_PACK.md)). `OptionsTest`가 모든 조합을 확인합니다.

## 앱의 옵션

| 옵션 | 이름 | 처음 | 적용되지 않을 때 | 보간에 전달되는 것 |
|---|---|---|---|---|
| 간격 고르게 | `even` | 켬 | | 끄면 `FG_UNEVEN` |
| 제스처 바 숨기기 | `bar` | 켬 | | 끄면 `FG_KEEPBAR` |
| 저지연 모드 | `lead`가 `low` | 끔 | | `FG_LOW_LATENCY` |
| 실험실: 목표 프레임 | `more` | 두 배(`0`) | 저지연 모드 | `60`은 `FG_GOAL=60`, `1`은 `FG_GOAL=120`. 엔진 6까지 120fps 스위치였고, 켜 둔 값 `1`이 그대로 120이 됩니다. 시점은 `live/sixty.hpp`가 정합니다 |
| 실험실: 또렷하게 그리기 | `sharp` | 끔 | | `FG_SHARP` |
| 실험실: 작은 화면 촘촘히 찾기 | `dense` | 끔 | 약 720p보다 큰 그림 | 더 고운 계획 |
| 실험실: NPU로 보간 | `npu` | 끔 | 목표 프레임이 두 배가 아닐 때, 쓸 수 있는 NPU가 없는 기기, 안드로이드 12 이하, NPU가 멈춘 게임 | `FG_NPU`(`live/java/Npu.java`). [NPU.md](NPU.md) |
| 해상도 줄여 처리 | `small` | 끔 | | 작은 크기의 계획 |
| 실험실: 화면 복사 없이 보간 | `tap` | 끔 | AYN·레트로이드가 아닌 기기(보이지 않음), 고르지 않은 게임 | `FG_TAP`(`live/java/Tap.java`) |
| 홈: 120Hz 유지 | `hold` | 켬 | | 없음. `Features`가 화면을 120Hz로 맞추고, 시스템이 60Hz로 묶으면 풉니다(`live/java/Pin.java`, `live/java/Rate.java`) |

적용되지 않는 옵션도 고른 값은 남습니다. 새 옵션은 `live/engine.txt`에 한 줄을 더하고 `Options`(화질)나 `Features`(그 밖의 일)에서 뜻을 정합니다. 앱의 화면 코드는 고치지 않습니다.

## 시험용 스위치

앱에는 없습니다. 시험 엔진은 이 가운데 고른 것을 앱의 실험실에 스위치로 보여 줄 수 있습니다([ENGINE_PACK.md](ENGINE_PACK.md)). `adb shell setprop debug.fg.log 1,FG_NOREST`처럼 켜면 다음에 보간이 시작될 때부터 적용됩니다. 끝나면 `setprop debug.fg.log 0`으로 되돌립니다.

| 스위치 | 하는 일 |
|---|---|
| `FG_TRACE` | 프레임마다 한 줄씩 기록합니다. `debug.fg.log 1`이면 켜집니다. |
| `FG_NOREST` | 원본이 이미 부드러워도 쉬지 않고 보간합니다. |
| `FG_NOTURN` | 그림을 패널 방향으로 미리 돌리지 않습니다. |
| `FG_NOTIMING` | 화면 시각을 알려 주지 않는 기기처럼 동작합니다. |
| `FG_CPUWAIT` | 캡처를 GPU 대신 CPU에서 기다립니다. |
| `FG_LINEAR` | 퀄컴 기기에서 압축된 캡처 버퍼를 쓰지 않습니다. |
| `FG_NOAREA` | 앱 화면만 복사할 영역을 찾지 못한 기기처럼, 시스템 바까지 화면 전체를 복사합니다. |
| `FG_GUARD=<ms>` | 캡처가 금지된 창(브라우저의 비밀 모드 등)이 있는지 보는 간격입니다. 0이면 보지 않습니다. 없으면 400입니다. `Live`를 직접 실행할 때만 씁니다. |
| `FG_NO_SERVERS` | 시스템 화면 라이브러리를 쓸 수 없는 기기처럼 `DisplayManager`로 복사합니다. 앱이 필요할 때 스스로 켜기도 합니다. |
| `FG_PLAIN` | 서브그룹을 쓰지 않는 셰이더를 씁니다. |
| `FG_NPU=1` | `libfgnpu.so`로 보간합니다. 맞지 않으면 `Engine.java`와 `Live`가 `tell npu <이유>`를 남기고 GPU 엔진을 씁니다. 종료 코드 20은 시작 시험 실패, 21은 대답 없음, 22는 오류 세 번, 23은 계속 느림, 24는 쓸 수 있는 NPU가 없음입니다. |
| `FG_NPU_TEST` | 시험 게임(`tools/npu_lab`, 연구 브랜치)의 그림에 적힌 번호대로 일부러 고장을 냅니다. 1 느림, 2 오류, 3 대답 없음, 4 강제 종료. |
| `FG_MORE=<ms>` | 새 그림을 주사마다 만들 가장 느린 원본 간격입니다. `Live`를 직접 실행할 때만 값을 줄 수 있습니다. |
| `FG_NODRAIN` | 그림이 모두 한 주사씩 늦을 때 한 장을 빼서 제자리로 돌리는 일(`live/drain.hpp`)을 하지 않습니다. |
| `FG_TAP=<패키지>` | AYN·레트로이드 전용. 화면 복사 대신 그 앱의 버퍼를 직접 받습니다(`root/DESIGN_KO.md`). 제조사 루트 서비스로 시작한 프로세스에서만 됩니다. 탭이나 따라갈 그림이 없으면 코드 4로 끝나고, `Features`(`live/java/Tap.java`)가 화면 복사로 다시 시작합니다. `FG_TAP_SIZE=<가로>x<세로>`는 그 그림의 크기입니다(`Engine.java`). |
| `FG_RECORD=<파일>` | 움직임이 큰 장면을 파일로 남깁니다. `Live`를 직접 실행할 때만 씁니다. **화면 내용이 담깁니다.** |

`FG_FPS`는 앱이 늘 켭니다(초마다 fps 한 줄). 0.21까지 있던 `FG_SPLIT`과 `FG_ABSLATE`는 비교가 끝나 지웠고, `FG_NOCOARSE`는 VRS가 따로 떨어져 필요 없어졌습니다. 0.22까지 있던 VRS(`FG_COARSE`), 탐색 줄이기, 동작 표시(`FG_NOMARKS`)는 0.23에서 기능과 함께 지웠습니다. 0.23까지 있던 원래 방식, 가벼운 처리(`FG_FLIP`), HUD 보호는 0.24에서 지웠습니다.
