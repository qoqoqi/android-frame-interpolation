# 옵션과 시험용 스위치

앱의 화질 옵션과 서로 겹치는 규칙은 [`live/engine.txt`](../live/engine.txt)에, 그 뜻은 [`app/src/Options.java`](../app/src/Options.java)에 있습니다. 둘 다 엔진의 일부라서 앱은 목록을 그리고 고른 값을 넘기기만 합니다([ENGINE_PACK.md](ENGINE_PACK.md)). `OptionsTest`가 모든 조합을 확인합니다.

## 앱의 옵션

| 옵션 | 이름 | 처음 | 적용되지 않을 때 | 보간에 전달되는 것 |
|---|---|---|---|---|
| 가벼운 처리 | `light` | 끔 | | 가벼운 계획 |
| 밀릴 때만 가벼운 처리 | `ease` | 켬(0.22.2로 올릴 때 새 방식이나 HUD 보호를 쓰고 있었으면 끔) | 가벼운 처리 | 가벼운 계획도 함께 두어, GPU가 빠듯할 때 보간이 스스로 바꿔 봅니다(`live/ease.hpp`). 가벼운 계획에는 새 방식도 HUD 보호도 없습니다. |
| 간격 고르게 | `even` | 켬 | | 끄면 `FG_UNEVEN` |
| 제스처 바 숨기기 | `bar` | 켬 | | 끄면 `FG_KEEPBAR` |
| 저지연 모드 | `lead`가 `low` | 끔 | | `FG_LOW_LATENCY` |
| 실험실: 새 보간 방식 | `fine` | 끔 | 가벼운 처리 | 새 방식의 계획 |
| 실험실: HUD 보호 | `hud` | 끔 | 가벼운 처리, 새 방식 | HUD 단계가 든 계획 |
| 실험실: 30fps 게임을 120fps로 | `more` | 끔 | 가벼운 처리, 기존 방식, 저지연 모드, 간격 고르게를 끔 | `FG_MORE` |
| 실험실: 해상도 줄여 처리 | `small` | 끔 | | 작은 크기의 계획 |
| 실험실: ColorOS에 120Hz 요청 | `oplus` | 끔 | OPPO·OnePlus·realme가 아닌 기기(보이지 않음) | 없음. 브로커가 시스템에 요청합니다(`app/src/Oplus.java`) |

적용되지 않는 옵션도 고른 값은 남습니다. 새 옵션은 `live/engine.txt`에 한 줄을 더하고 `Options`에서 뜻을 정합니다. 앱의 화면 코드는 고치지 않습니다.

## 시험용 스위치

앱에는 없습니다. 시험 엔진은 이 가운데 고른 것을 앱의 실험실에 스위치로 보여 줄 수 있습니다([ENGINE_PACK.md](ENGINE_PACK.md)). `adb shell setprop debug.fg.log 1,FG_NOREST`처럼 켜면 다음에 보간이 시작될 때부터 적용됩니다. 끝나면 `setprop debug.fg.log 0`으로 되돌립니다.

| 스위치 | 하는 일 |
|---|---|
| `FG_TRACE` | 프레임마다 한 줄씩 기록합니다. `debug.fg.log 1`이면 켜집니다. |
| `FG_NOREST` | 원본이 이미 부드러워도 쉬지 않고 보간합니다. |
| `FG_FLIP` | 보통 계획과 가벼운 계획을 1초마다 바꿉니다. |
| `FG_NOTURN` | 그림을 패널 방향으로 미리 돌리지 않습니다. |
| `FG_NOTIMING` | 화면 시각을 알려 주지 않는 기기처럼 동작합니다. |
| `FG_CPUWAIT` | 캡처를 GPU 대신 CPU에서 기다립니다. |
| `FG_LINEAR` | 퀄컴 기기에서 압축된 캡처 버퍼를 쓰지 않습니다. |
| `FG_NOAREA` | 앱 화면만 복사할 영역을 찾지 못한 기기처럼, 시스템 바까지 화면 전체를 복사합니다. |
| `FG_NO_SERVERS` | 시스템 화면 라이브러리를 쓸 수 없는 기기처럼 `DisplayManager`로 복사합니다. 앱이 필요할 때 스스로 켜기도 합니다. |
| `FG_PLAIN` | 서브그룹을 쓰지 않는 셰이더를 씁니다. |
| `FG_MORE=<ms>` | 새 그림을 주사마다 만들 가장 느린 원본 간격입니다. `Live`를 직접 실행할 때만 값을 줄 수 있습니다. |
| `FG_RECORD=<파일>` | 움직임이 큰 장면을 파일로 남깁니다. `Live`를 직접 실행할 때만 씁니다. **화면 내용이 담깁니다.** |

`FG_FPS`는 앱이 늘 켭니다(초마다 fps 한 줄). 0.21까지 있던 `FG_SPLIT`과 `FG_ABSLATE`는 비교가 끝나 지웠고, `FG_NOCOARSE`는 VRS가 따로 떨어져 필요 없어졌습니다. 0.22까지 있던 VRS(`FG_COARSE`), 탐색 줄이기, 동작 표시(`FG_NOMARKS`)는 0.23에서 기능과 함께 지웠습니다.
