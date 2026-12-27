# 진단 기록에 들어가는 것

[English](#what-the-report-contains)

기록은 기기 안에만 남고, 앱이 스스로 보내지 않습니다. 버튼을 눌러 직접 올리거나 붙여 넣을 때만 밖으로 나갑니다.

| 앱의 진단 정보 | 왜 필요한가 |
|---|---|
| 앱 버전, 기기 제조사와 모델, 칩, Android 버전과 빌드 번호 | 특정 기기나 버전에서만 생기는 문제인지 보려고 |
| 화면마다 해상도, 지금 주사율, 가능한 주사율 | 보간이 쉬거나 60Hz로 묶이는 이유를 보려고 |
| 앱 설정(켜는 방식, 고른 게임의 **개수**, 각 스위치) | 설정 때문인지 보려고 |
| 등록과 권한 여부, USB·무선 디버깅과 와이파이가 켜져 있는지, 연결용 열쇠가 동작하는지 | 연결이 안 되는 이유를 보려고 |
| 엔진 번호와 이름, 업데이트 확인이 실패했으면 그 이유(오류 종류와 GitHub 쪽 주소) | 어느 엔진의 문제인지, 왜 업데이트가 안 되는지 보려고 |
| 배터리 최적화, 절전 모드, 발열 단계, 최근에 앱이 종료된 시각과 이유 3건 | 시스템이 앱을 끄는 기기인지 보려고 |
| 최근 연결 시도: 시각, 단계마다 걸린 시간, 오류 문구 | 어느 단계에서 막혔는지 보려고 |
| 연결 프로그램의 최근 기록: GPU 이름과 드라이버 버전, 보간이 멈춘 이유와 종료 코드 | 지원하지 못하는 GPU인지, 오류로 멈췄는지 보려고 |
| 보간 통계: 초당 프레임, 프레임 간격, 늦거나 빠진 프레임, GPU 시간 | 끊김이나 느려짐을 보려고 (보간 중이거나 마지막 보간의 것) |
| 마지막 보간: 이어진 시간, 끝난 지 얼마나 됐는지, 평균 fps와 보간하지 않고 쉰 시간, 스스로 멈췄으면 그 까닭 | 게임에서 앱으로 돌아오면 보간이 끝나므로, 게임 중의 상태를 남기려고 |
| 그때의 화면: 보간 크기와 패널 크기, 회전, 미리 돌려 그렸는지, 주사율, 화면 층의 수와 GPU로 합친 수, 놓친 화면과 주사율이 바뀐 횟수 | 번쩍임이 화면 회전이나 합성, 주사율 전환 때문인지 보려고 |

| 설치 도구의 기록 | 왜 필요한가 |
|---|---|
| 설치 도구와 Windows 버전, adb를 찾았는지 | PC 쪽 문제인지 보려고 |
| 기기 모델, Android 버전, 앱 버전, 등록과 연결 여부, 화면에 나온 문구 | 어디까지 됐는지 보려고 |
| 실행한 adb 명령과 그 출력 | 어느 명령이 왜 실패했는지 보려고 |

**넣지 않는 것:** 화면 내용, 게임 이름, 와이파이 이름과 주소, 기기 일련번호, 계정, 연결용 열쇠. 설치 도구의 기록에서는 일련번호, IP 주소, Windows 사용자 폴더를 가립니다.

**알아 둘 점:** 앱은 Android의 시스템 로그를 읽지 않습니다. 그래서 시스템이나 GPU 드라이버 안에서 난 오류는 종료 코드까지만 남습니다. GitHub 주소에는 길이 제한이 있어, 기록이 길면 오래된 줄이 빠지고 "(앞부분 생략)"이라고 나옵니다. 전체 기록은 같이 복사되어 있으니 붙여 넣으면 됩니다.

# What the report contains

Reports stay on the device. The app does not send them by itself; they leave only when you press a button to post them or paste them yourself.

| Diagnostics of the app | Why |
|---|---|
| App version, maker and model of the device, chip, Android version and build number | To see whether a problem belongs to one device or version |
| Resolution, current and possible refresh rates of each screen | To see why interpolation rests or is held at 60 Hz |
| App settings (mode, the **number** of chosen games, each switch) | To see whether a setting causes it |
| Registration and permissions, whether USB and wireless debugging and Wi-Fi are on, whether the connection key works | To see why it does not connect |
| Battery optimisation, power saving, heat level, the last three times the app was ended and why | To see whether the system stops the app |
| Recent connection attempts: time, duration of each step, error text | To see at which step it got stuck |
| Recent log of the helper program: GPU name and driver version, why interpolation stopped, exit code | To see whether the GPU is unsupported or an error stopped it |
| Interpolation figures: frame rate, frame intervals, late or missing frames, GPU time | To see stutter and slowdowns (of the running or the last interpolation) |
| The last interpolation: how long it ran and how long ago, average fps and time spent resting, why it stopped if it stopped by itself | Interpolation ends when you return from the game to the app, so this keeps the state during the game |
| The screen at that time: interpolation and panel size, rotation, whether it was drawn pre-rotated, refresh rate, number of layers and of those composed by the GPU, missed frames and refresh rate changes | To see whether flashing comes from rotation, composition or refresh rate changes |

| Log of the installer | Why |
|---|---|
| Versions of the installer and Windows, whether adb was found | To see whether the problem is on the PC |
| Device model, Android and app version, registration and connection, the messages shown | To see how far it got |
| The adb commands run and their output | To see which command failed and why |

**Never included:** screen content, game names, Wi-Fi names and addresses, serial numbers, accounts, connection keys. The installer's log masks serial numbers, IP addresses and the Windows user folder.

**Note:** the app does not read Android's system log, so of errors inside the system or the GPU driver only the exit code is known. GitHub addresses have a length limit: if the log is long, the oldest lines are left out and "(앞부분 생략)" (beginning left out) is shown. The full log is copied to the clipboard as well, so you can paste it.
