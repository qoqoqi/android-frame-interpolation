# 프레임 보간 실기 측정

PC에서 USB 디버깅으로 연결한 기기의 보간 엔진을 잠시 실행합니다. 설치된 APK의 Live와 Plan, 브로커가 풀어 놓은 네이티브 라이브러리와 셰이더를 사용합니다. 현재 체크아웃의 변경을 시험하려면 그 버전을 먼저 설치하고 브로커를 시작하세요. 새 앱 설치, 시스템 설정 변경, 화면 녹화는 도구가 하지 않습니다.

## 준비

1. 앱 0.15.0 이상을 설치하고 연결을 완료한 다음 앱에서 보간을 끕니다. 테스트 중에는 자동으로 다른 보간 프로세스가 켜지지 않게 합니다.
2. PC에 Python 3.10 이상, JDK 17 이상(java·javac), adb, Android SDK 플랫폼 35와 Build Tools 35.0.0을 준비합니다. ANDROID_HOME에 SDK 폴더를 지정합니다. Windows 기본 SDK 경로도 인식합니다.
3. 화면을 켜고 잠금을 풉니다. 테스트보다 화면 꺼짐 시간이 길어야 합니다. 합성 패턴은 화면을 덮지만 터치는 아래 앱으로 전달될 수 있으므로 홈 화면에서 실행하고 기기를 조작하지 마세요.
4. 저장소 최상위에서 실행합니다. Windows에서는 python 대신 py도 됩니다. 여러 기기는 -s SERIAL로 선택합니다. adb 경로는 --adb로 지정합니다.

~~~sh
python tools/frame_probe.py --scene check
python tools/frame_probe.py --scene 30 --mode bypass
python tools/frame_probe.py --scene 30
python tools/frame_probe.py --scene jitter30
python tools/frame_probe.py --scene 60
python tools/frame_probe.py --scene 65
python tools/frame_probe.py --scene sweep --seconds 32
python tools/frame_probe.py --scene game --seconds 60 --warmup 10
~~~

check는 기기·앱 버전과 화면 정보를 출력합니다. STATE 2는 화면이 켜진 상태입니다. 측정은 기본 20초이며 6~600초 사이로 지정합니다. 기기 임시 폴더를 만들고 끝나면 정리합니다. 연결이 끊기면 프로세스는 지정 시간보다 10초 긴 제한 시간 뒤 종료되지만 임시 폴더는 남을 수 있습니다.

## 권장 순서

| 시험 | 조건 | 확인할 내용 |
|---|---|---|
| 비교 기준 | 같은 장면에서 bypass와 interp 각각 실행 | bypass도 캡처·출력을 거칩니다. 보간 없는 경로와 비교하고 실제 게임의 자체 지연과 구분합니다. |
| 정속 | 30·40·60·65·70 중 선택 | 120Hz에서 30→60은 약 16.7ms, 60→120은 약 8.3ms 간격입니다. 40→80은 균일하게 나눌 수 없습니다. 65·70에서는 두 주기 간격의 빈도를 봅니다. |
| 가변 | sweep은 60→65→70→79→63을 2초씩 반복 | P99, 최장 간격, 표시 누락과 품질 전환을 확인합니다. 120Hz 권장. |
| 화질 | 패턴의 세로줄, 이동하는 원, 가운데 막대, 고정 눈금 | 경계 번짐, 가려졌다 나타나는 부분의 잔상, 고정 표시의 변형을 육안으로 봅니다. |
| 실제 부하 | 오프라인 게임을 미리 열고 game 선택 | 같은 구간을 같은 밝기·주사율·시작 온도로 반복합니다. 장면 전환, 메뉴 복귀, 발열 후 경량 전환을 확인합니다. |

패턴은 Choreographer 콜백에서 엔진 입력 Surface로 직접 그립니다. 게임 미러링 비용은 빠지며 자동 휴식도 끕니다. 입력은 화면 주사율과 그리기 부하의 영향을 받으므로 목표값과 실제 in_fps를 비교하세요. game은 Live의 화면 미러링과 휴식 동작을 사용합니다. 두 경로 모두 자동 Lead와 일반·경량 계획으로 실행하며 앱의 강제 주사율 유지나 프로필은 적용하지 않습니다. 화면 방향과 주사율은 실행 중 고정하세요.

## 결과 읽기

기본 출력은 out/probe-날짜-시간 폴더입니다. --out으로 새 폴더를 지정할 수 있습니다.

- report.html은 브라우저로 열어 출력 간격과 5초 단위 엔진 통계를 봅니다. summary.json은 같은 결과를 비교용으로 저장합니다. START·END는 시스템 열 상태, 배터리 잔량(%), 배터리 온도(0.1°C)입니다. 기기에서 제공하지 않는 값은 빠집니다.
- frames.csv는 원본 R과 보간 M 각각의 캡처·실제 표시·예약 시각(ns) 및 간격·지연(ms)을 담습니다. 첫 2초는 기본 제외합니다. 출력 FPS는 유효한 표시 사이의 간격 수를 경과 시간으로 나눕니다. 지연은 캡처부터 표시까지이며 터치 지연은 측정하지 않습니다.
- 중앙 오차는 연속된 R-M-R 중 M과 다음 R이 같은 캡처에서 만들어진 경우에만 계산합니다. 표본이 없으면 빈 값입니다. 작은 오차만으로 전체 출력이 매끄럽다고 판단할 수 없습니다.
- 5초 통계에는 워밍업도 포함되며 마지막 미완성 구간은 빠집니다. light와 rest는 구간 끝의 경량·휴식 여부, lead는 선행 주기 수입니다. late는 예약보다 한 주기 넘게 늦은 비율(%)이고 worse는 엔진의 상대 지연 판정 횟수입니다. lost는 표시 피드백에서 추정한 누락, dropped는 캡처 건너뜀, skipped는 제출 전 생략, wasted는 선제 제출 후 중복으로 판정된 횟수입니다.
- 표시 피드백은 늦게 도착하고 종료 시 일부가 잘릴 수 있습니다. 무효 시각이나 짧은 표본은 재측정 경고와 종료 코드 2로 표시합니다. 휴식·주사율 변경 경고가 있으면 안정 구간과 분리하세요. 표시 기록이 없으면 측정 실패입니다.
- run.trace는 로컬에 저장됩니다. 공유 전 기기 모델과 로그 내용을 확인하세요. 기존 기록은 SDK와 기기 없이 다시 분석할 수 있습니다.

~~~sh
python tools/frame_probe.py --trace 경로/run.trace --warmup 5
python tools/frame_probe_test.py
~~~

## 30fps 입력의 표시 간격

`jitter30`은 120Hz에서 화면 콜백 5회와 3회, 60Hz에서 3회와 1회를 번갈아 기다립니다. 그림은 30fps로 한 장씩 진행합니다. 콜백 누락 시 실제 입력 간격은 달라질 수 있으니 run.trace의 in_gaps도 확인하세요. 일반 `30`과 함께 원본과 수정본을 번갈아 비교하세요.

두 장면의 보간 측정에서 60Hz와 120Hz는 각 표시 간격을 가장 가까운 주사 횟수로 반올림해 각각 1칸과 2칸에서 벗어난 비율을 표시합니다. 짧은 간격도 이탈입니다. 평균 출력 FPS가 같더라도 이탈률과 P95가 다를 수 있습니다. 주사율 변경 기록이 있으면 이 지표를 생략합니다.

## 디스플레이 동기화와 프레임별 추적

같은 기기에서 고정 30fps와 디스플레이 동기화를 번갈아 비교합니다. 설치한 앱에 추적 기능이 없으면 이 브랜치에서 빌드한 기기용 liblive.so를 지정합니다. 지정한 파일은 이번 실행의 임시 디렉터리에서만 사용합니다. 기기에 있는 Live, Plan, 셰이더와 호환되는 빌드가 필요합니다.

~~~sh
python tools/frame_probe.py --scene 30 --timing --lib out/live/liblive.so --seconds 15 --out out/fixed
python tools/frame_probe.py --scene sync30 --timing --lib out/live/liblive.so --seconds 15 --out out/sync
python tools/frame_probe.py --trace out/sync/run.trace --out out/replay
~~~

- 30은 경과 시간 기준입니다. sync30은 120Hz에서 Choreographer 콜백 4회, 60Hz에서 2회마다 그림을 한 장씩 진행합니다. 실제 콜백 속도에 따라 초당 입력 수가 달라집니다. 콜백 누락이나 주사율 변경이 있으면 입력 간격을 확인하고 재측정하세요.
- --timing은 FG_TIMING=1로 상세 로그를 켭니다. 표시된 프레임을 기준으로 timing.csv를 만듭니다. 같은 캡처의 보간(M)과 원본(R)은 서로 다른 present_id를 가지며 한 번의 제출을 공유할 수 있습니다. 나중에 들어온 GPU 기록도 ID로 연결합니다. 누락된 값은 빈칸입니다. 기존 frames.csv 형식은 그대로입니다.
- capture_ns는 입력 타임스탬프, seen_ns는 엔진에서 이를 읽은 직후의 시각입니다. submit_start/end_ns와 present_start/end_ns는 각각 Vulkan 큐 제출과 표시 요청 호출 전후의 CPU 단조 시각입니다. due_ns와 shown_ns는 예약과 실제 표시 시각입니다. earliest_ns와 margin_ns는 VK_GOOGLE_display_timing이 반환한 가장 이른 표시 가능 시각과 여유 시간입니다.
- gpu_motion_ms와 gpu_output_ms는 기존 GPU 쿼리의 구간 길이입니다. fence_observed_ns는 CPU가 제출 완료를 확인한 시각이므로 GPU 완료 시각의 상한입니다. 묶음 제출이면 두 프레임이 하나의 펜스를 공유합니다. 추가 GPU 대기는 없지만 상세 로그 자체의 측정 부담은 있을 수 있습니다.
- 30, sync30, jitter30의 고정 60·120Hz 보간 측정에서 목표보다 긴 간격을 분류합니다. planned는 예약 간격도 길었던 경우, display는 예약 간격이 목표 이내였던 경우입니다. missing_id는 중간 ID가 빠졌고 unknown은 연결 정보가 부족합니다. offset_change_ms는 실제 간격에서 예약 간격을 뺀 값입니다. 이 구분만으로 GPU나 합성기의 책임을 확정할 수 없습니다.
