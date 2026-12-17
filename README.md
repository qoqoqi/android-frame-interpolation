# 프레임 보간

루팅하지 않은 안드로이드 기기에서 화면의 프레임 사이에 새 프레임을 만들어 넣는 앱입니다. 30fps 게임은 60fps로, 60fps 게임은 120fps로 보여 줍니다. 유튜브 같은 영상에도 쓸 수 있습니다.

*Frame interpolation for the screen of unrooted Android devices: 30 to 60 and 60 to 120 fps for any game or video. The app and its manual are in Korean; code comments are in English.*

개인이 만든 **시험판(0.9)** 입니다. 모든 기기에서의 동작은 보장하지 못합니다.

![앱 첫 화면](app/guide/app.png)

## 쓰는 법
1. [Releases](../../releases)에서 `zip`을 받아 압축을 모두 풉니다.
2. 기기에서 USB 디버깅을 켜고 PC에 연결합니다.
3. `프레임보간 설치도구.exe`를 실행해 **설치**를 누릅니다.
4. 기기의 **프레임 보간** 앱에서 게임을 고르고 **선택한 게임에서만 켜기**를 누릅니다.

자세한 설명은 `zip` 안의 `사용설명서.html`에 있습니다.

### 필요한 것
- Android 12 이상, 64비트 ARM 기기
- Windows 10 또는 11 PC (설치할 때)
- 60fps 게임을 120fps로 보려면 120Hz 화면

### 확인한 기기
| 기기 | Android | 확인한 버전 |
|---|---|---|
| Retroid Pocket Duo | 16 | 0.9 |
| Retroid Pocket Nova | 13 | 0.9 |
| 레노버 태블릿 TB324ZC | 16 | 0.9 직전 시험판 |

모두 스냅드래곤(Adreno) 기기입니다. 다른 회사의 GPU에서는 시험하지 못했습니다.

## 알아 둘 점
- **지연이 생깁니다.** 다음 프레임을 기다려야 해서 화면이 35~40ms쯤 늦습니다. 격투나 리듬 게임에는 맞지 않습니다.
- **빠른 물체 주변이 번지거나 겹쳐 보일 수 있습니다.** 0.9는 장면이 확 바뀌는 순간에 두 장면이 잠깐 섞입니다(0.10에서 고칠 예정).
- **배터리와 발열이 늘 수 있습니다.** 얼마나 느는지는 재지 않았습니다.
- **온라인 게임에서는 쓰지 않는 것을 권합니다.** 운영 정책에 따라 제재 대상이 될 수 있습니다.
- 일부 금융 앱이나 게임은 USB 디버깅이 켜져 있으면 실행되지 않을 수 있습니다.

## 권한과 개인정보
- 앱은 adb(USB 디버깅) 권한으로 화면을 읽고 보간한 화면을 띄웁니다. **화면은 기기 안에서만 처리하고, 저장하거나 보내지 않습니다.**
- 기기를 다시 켠 뒤 PC 없이 쓰려면 "자동 연결"을 등록할 수 있습니다. 이때 앱은 adb로 할 수 있는 일을 모두 할 수 있는 열쇠를 갖습니다. 등록은 선택이고 앱에서 해제할 수 있습니다.
- 무엇을 왜 갖는지는 [동작 방식](docs/HOW_IT_WORKS.md#권한)에 적었습니다.

## 소스
| 폴더 | 내용 |
|---|---|
| [`motion`](motion) | 움직임 탐색과 합성: 실행 계획과 GLSL 셰이더 |
| [`engine`](engine) | 계획을 Vulkan으로 실행하고 화면에 내보내는 부분 |
| [`live`](live) | 화면 복제, 프레임 간격 맞추기, 부담에 따른 자동 조절 |
| [`app`](app) | 안드로이드 앱, 브로커, Windows 설치 도구, 사용설명서 |

- [동작 방식](docs/HOW_IT_WORKS.md)
- [직접 빌드하기](docs/BUILD.md)
- [변경 내역](CHANGELOG.md)

엔진은 신경망 모델을 쓰지 않습니다.

## 참고한 것
엔진의 큰 구조는 [MAKO FG](https://github.com/eugeniosegala/MAKO)를 참고했습니다. 공개된 문서를 읽었고, 소스가 공개되지 않은 런타임을 디컴파일해 함수와 처리 단계의 이름, 호출 순서를 본 뒤에 설계했습니다.

코드와 셰이더는 새로 작성했습니다. MAKO를 비롯한 다른 프레임 생성 제품의 코드, 셰이더, 모델은 들어 있지 않습니다. 이 프로젝트는 MAKO 제작자와 관계가 없고, 확인이나 승인을 받은 것도 아닙니다.

*The overall structure of the engine is informed by MAKO FG: its public documents, and the names and call order of functions and stages seen by decompiling its closed runtime. The code and shaders here are newly written; no code, shaders or models of MAKO or other products are included. Not affiliated with or endorsed by its author.*

## 문제 알리기
[Issues](../../issues/new?template=problem.yml)에 기기 이름, Android 버전, 게임 이름, 앱 맨 위의 상태 문구를 적어 주세요. 준비 중인 0.10부터는 앱 맨 아래의 **GitHub에 알리기**를 누르면 기기와 연결 기록이 채워진 채로 열립니다. 이슈는 누구나 볼 수 있으니 개인 정보는 적지 마세요.

## 라이선스
[GPL-3.0-or-later](LICENSE). 함께 쓰는 다른 소프트웨어는 [THIRD_PARTY.md](THIRD_PARTY.md)에 있습니다.
