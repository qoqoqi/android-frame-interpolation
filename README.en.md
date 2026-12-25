# Frame interpolation for Android

[한국어](README.md) | **English**

An app that makes new frames between the frames on the screen of an Android device, without root. A 30 fps game is shown at 60 fps, a 60 fps game at 120 fps. It also works for video, such as YouTube.

This is one person's project. The current version is **0.23.4**. It is not guaranteed to work on every device.

> [!IMPORTANT]
> **If you try it, please send feedback.** I only have a few devices to test on, so your reports are the only way to know whether it works on others.
> - **A simple "it works" helps a lot.** If it does not work or looks wrong, please tell me all the more.
> - In the app, open **앱 정보** (About) → **로그인 없이 보내기** (Send without signing in). It opens a form with your device details filled in (since 0.21). If the app does not open, use the [form](<https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform>) directly. No sign-in needed. The form is in Korean, but you can answer in English.
> - If you use GitHub, an [issue](../../issues/new?template=problem.yml) is welcome too, in English or Korean. [What the report contains](#what-the-report-contains)

![First page of the app](app/guide/app.png)

**The app and the installer are in Korean only up to 0.21.** Since 0.22 they are in English unless the system is set to Korean. This page gives the Korean label of each button with the English one next to it. The manual is in Korean. If this page and the [Korean README](README.md) differ, the Korean one is newer.

## How to use it
This is the way with a Windows PC. Without one, see [Installing without a PC](#installing-without-a-pc).
1. Download the `zip` from [Releases](../../releases) and unpack all of it.
2. Turn on USB debugging on the device and connect it to the PC.
3. Run `프레임보간 설치도구.exe` (the installer) and press **설치** (Install). The program is not signed, so Windows SmartScreen may show "Windows protected your PC". Press **More info**, then **Run anyway**.
4. Open the **프레임 보간** (Frame interpolation) app on the device, choose your games with **게임 고르기** (Choose games) and press **고른 게임만** (Chosen games).

The other two modes are **끄기** (Off) and **항상 켜기** (Always on, also for video and other apps).

### Installing without a PC
All you need is the device and Wi-Fi (since 0.18.5).
1. In the browser of the device, download `frame-interpolation-<version>.apk` from [Releases](../../releases) and install it.
2. In the app, press **이 기기에서 등록하기** (Register on this device). The app checks developer options, USB debugging, Wi-Fi and notifications, and has a button to the right settings page for whatever is missing.
3. Press **설정 열고 코드 넣기** (Open settings and enter the code), then open **Pair device with pairing code** under Wireless debugging. Stay on that page and type the 6-digit code into **코드 입력** (Enter code) in the app's notification at the top. The code window closes when you go back to the app.
4. You are done when it says "등록했습니다" (Registered). From then on the app connects by itself over Wi-Fi, also after a restart.

Checked on the Retroid Pocket Duo (0.18.5) and on the single-screen Retroid Pocket Nova (0.19).

![Entering the pairing code in the notification](app/guide/notice.png)

### After restarting the device
The connection made by the installer ends when the device restarts. On some devices it can also end during use. There are two ways to connect again.
- **With the PC:** plug in USB and press **지금 USB로 연결** (Connect over USB now) in the installer.
- **Register the device (recommended):** press **등록** (Register) at step 3 of the installer, or **이 기기에서 등록하기** in the app. From then on the app connects by itself over Wi-Fi. To do so it turns on **Wireless debugging** in the developer options for a few seconds, connects to its own device and turns it off again.
- **Registering with the installer** only starts when a one-time token file is in the app's own folder, put there by the installer over USB debugging. Other apps cannot write there, so they cannot fake a registration. For the same reason **an old installer cannot register this version.** Use the one that came in the same download. Devices that are already registered are not affected.

**A registration may be deleted after 7 days.** By default Android removes keys that are 7 days old. Go to **연결** (Connection) → **등록 유효 기간** (Registration lifetime) in the app, open the developer options and turn on **Disable adb authorization timeout** to keep it. The app does not change this setting itself.

Automatic connection makes the device ask for permission.
- When registering with the installer, a window asks whether to **allow USB debugging**. Tick **Always allow** and allow it.
- Another window asks whether to **allow wireless debugging**. Tick **Always allow on this network** and allow it. Android asks this **once for every Wi-Fi network**, so it comes up again at another home or on a hotspot. If you do not allow it, the system turns wireless debugging off and the app cannot connect.
- If you missed the window, turn on **Wireless debugging** in the developer options yourself, allow it, and press **지금 연결** (Connect now) in the app.
- On public Wi-Fi with many strangers it is safer not to allow it. Automatic connection may not work on networks that keep devices from reaching each other.

**Taking the registration back:** **연결** → **등록 해제** (Unregister) turns automatic connection off and gives the permissions back. The app keeps its adb key, so that registering again does not add another entry under "Paired devices". To delete the key as well, press **신뢰 지우기** (Forget trust), which appears after unregistering. The app cannot remove the fg-control entries left in the system's list; delete those yourself.

### Updating
> **Coming from 0.17 or older, install it anew.** The way of registering changed in 0.18, and older installers cannot register. Download the newest `zip`, unpack it and press **설치** in the new installer. Your settings and an existing registration are kept. You can delete the old installer folder.

**업데이트 확인** (Check for updates) in the app tells you whether there is a new version. If so, press **지금 업데이트** (Update now) and allow it in Android's install window. No PC needed, and settings and registration are kept. (Since 0.11. Up to 0.10, update with the new installer.)

### What you need
- A 64-bit ARM device with Android 12 or newer
- A Windows 10 or 11 PC, only for the installer. Installing without a PC needs Wi-Fi
- A 120 Hz screen to see 60 fps games at 120 fps

### Devices tested
| Device | Android | Interpolation checked with | 0.23.3 |
|---|---|---|---|
| Retroid Pocket Duo | 16 | a test build of 0.22.1 with one fix added | installs and connects |
| Retroid Pocket Nova | 13 | a test build of 0.22.2 with one fix added | installs and connects |
| Lenovo tablet TB324ZC | 16 | 0.23.1 | installs and connects, holds 120 Hz |
| AYN Odin3 | 15 | not checked by me | installs and connects |

Interpolation was mostly checked with test patterns and test apps. Recent versions have not had long runs in real games.

All of these are Snapdragon (Adreno) devices. GPUs of other makers have not been tested. Devices confirmed by users are listed in the [Korean README](README.md#사용자가-확인한-기기). [Tell me about yours](#feedback-and-problems).

## Good to know
- **It adds latency.** The app has to wait for the next frame, so the picture is about 30 to 40 ms late (measured with 0.17 on the Retroid Pocket Duo, 60→120: real frames 31 to 32 ms late on average). It does not suit fighting or rhythm games.
- **Fast objects may look smeared or doubled around the edges.** When the scene changes suddenly, the two scenes may mix for a moment. 0.10 reduced this, but it remains in dark and soft pictures. 0.16 reduced doubled still captions and HUD text.
- **Experimental features are together under 실험실 (Lab)** since 0.22; up to 0.21 they are under 화질 (Picture). All are off at first and each has its own switch. The app turns off what cannot be used together. They have not been checked enough in real games, so please tell me how they went.

| When | Turn on | Note |
|---|---|---|
| Outlines of moving objects break up | **새 보간 방식** (New method, since 0.21) | Also took 25 to 30 % less GPU time for interpolation with test patterns. Better left off where the same pattern repeats, such as wire mesh or tiles. [Details](docs/QUALITY_SEARCH.md) (Korean) |
| You want a 30 fps game at 120 fps | **30fps 게임을 120fps로** (30 fps games to 120 fps, since 0.22) | Turns the new method and even spacing on as well. Controls respond about 8 ms later. |
| You want 30 fps cutscenes left as they are | **30fps 장면에서 보간 멈춤** (Pause in 30 fps scenes) | Pauses after about a second at 30 fps or less and goes on when the game is faster. Leave it off for games that always run at 30. Cannot be used with 30 fps games to 120 fps. |
| Spacing is uneven in a 45 or 72 fps game | **게임 fps에 주사율 맞추기** (Match the screen rate to the game) | 90 Hz for 45 fps, 144 Hz for 72 fps, on screens that have the rate. The screen may flicker at a change. |
| You want interpolation to use less GPU | **새 보간 방식** (New method); if it is still too heavy, **가벼운 처리** (Light processing) on the picture page | **VRS로 그리기** (Draw with VRS) and **움직임 탐색 줄이기** (Shorter motion search) were removed in 0.23: the new method is lighter and looks better. |
| The frame rate does not double on a device with a large screen | **해상도 줄여 처리** (Reduced size, since 0.22) | The picture gets a little softer and the GPU load drops. Not yet checked on a tablet. |
| Fixed HUD or text looks torn | **HUD 보호** (HUD protection, since 0.18.5) | May flicker in some games. Took about 0.23 ms more GPU time per frame on the Duo. The new method has something similar built in, so the two are not used together. |

- **Battery use and heat may go up.** How much has not been measured.
- **Better not use it in online games.** Depending on their rules you could be penalised.
- **To cut display latency in 60 fps games** on a 120 Hz screen, choose **저지연 모드** (Low latency) under **화질** (since 0.18.5, off by default). When the display queue gets long, it leaves out some interpolated frames.
- **If only the wallpaper is black after leaving a game,** turn off **제스처 바 숨기기** (Hide the gesture bar) under **화질**. This was reported to happen now and then on the AYN Odin3 (#30). Opening and closing any app brings the wallpaper back.
- Some banking apps and games may refuse to run while USB debugging is on.

### How the usual method and the new method differ
Both compare two frames in a row, find where things moved and make the picture in between. They differ in how they search and how they draw.

| | Usual method (default) | New method (Lab) |
|---|---|---|
| Finding motion | By brightness | By colour as well; searches small pictures, then picks the values that fit best |
| Better at | Repeating patterns such as wire mesh or tiles | Outlines of moving objects, fixed text and HUD |
| Weaker at | Outlines break up and look doubled more often | Repeating patterns. Misses a scene change a little more often |
| Works together with | HUD protection | 30 fps games to 120 fps |
| Picture quality (PSNR, higher is better) | 28.2 dB | 29.2 dB |
| GPU time for one interpolation | Duo 4.34 ms, Nova 2.80 ms | Duo 3.03 ms, Nova 2.11 ms |

Quality was measured on a PC with footage of five games, GPU time on the devices with test patterns (60 to 120 fps), both with the 0.20.1 beta. These are not comparisons in real games. Very thin objects can break up with both. If outlines break up or the GPU is short, try the new method; if floor or wall patterns seem to wobble, turn it off. [Details](docs/QUALITY_SEARCH.md) (Korean)

## Permissions and privacy
- The app uses adb (USB debugging) rights to read the screen and to show the interpolated picture. **The picture is only processed on the device. It is not stored or sent.**
- To use the app without a PC after a restart you can register it for automatic connection. The app then holds a key that can do everything adb can do, and the permission to change system settings, which it uses to turn wireless debugging on and off. Registering is optional and can be undone in the app. If the app were ever compromised, this key would be too, so keep that in mind when you decide.
- The app looks up the newest release number of this repository only when you press **업데이트 확인**, and downloads a new version when you press **지금 업데이트**. The installer checks once when it starts. No device details or usage data are sent. GitHub sees your IP address, as with any website. The app never checks by itself.
- **로그인 없이 보내기** first shows you what would be sent. When you press **열기** (Open), a Google form opens and that content goes to Google; it only counts as an answer when you press **Submit** in the form. It holds the device, screen, app settings, connection state and recent errors. It does not hold Wi-Fi names or addresses, serial numbers, screen content or game names. Only the maker of the app sees the answers. Only from answers that agree to it, the device name, chip, versions and result go into the public list of devices.
- What the app holds and why is described in [How it works](docs/HOW_IT_WORKS.md#권한) (Korean).

## Source
| Folder | Content |
|---|---|
| [`motion`](motion) | Motion search and synthesis: the execution plan and GLSL shaders |
| [`engine`](engine) | Runs the plan with Vulkan and puts the result on the screen |
| [`live`](live) | Screen mirroring, frame pacing, automatic adjustment to the load |
| [`app`](app) | The Android app, the broker, the Windows installer and the manual |

Code comments are in English. The documents are in Korean: [how it works](docs/HOW_IT_WORKS.md), [building](docs/BUILD.md), [measuring frames on a device](docs/FRAME_PROBE.md), [roadmap to 1.0](docs/ROADMAP.md), [changes](CHANGELOG.md).

The engine does not use a neural network.

## Credits
The overall structure of the engine is informed by [MAKO FG](https://github.com/eugeniosegala/MAKO): its public documents, and the names and call order of functions and stages seen by decompiling its closed runtime. The design came after that.

The code and shaders here are newly written. No code, shaders or models of MAKO or other frame generation products are included. This project is not affiliated with or endorsed by the author of MAKO.

## Feedback and problems
- **Without a GitHub account:** use the [feedback form](<https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform>). No sign-in needed. Since 0.21, **앱 정보** → **로그인 없이 보내기** opens it with the diagnostics filled in. "It works" is a helpful answer too.
- **If the app opens:** press **GitHub에 알리기** (Report on GitHub) at the bottom of the app. A new issue opens in the browser with the diagnostics filled in. Without GitHub, press **진단 정보 복사** (Copy diagnostics). (Since 0.10)
- **If installing or registering fails:** press **기록 복사** (Copy log) at the bottom of the installer and paste it into an [issue](../../issues/new?template=problem.yml). (Since 0.10)

Anyone can read issues. Please look over the content before posting.

### What the report contains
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

## License
[GPL-3.0-or-later](LICENSE). Other software used here is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
