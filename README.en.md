# Frame interpolation for Android

[한국어](README.md) | **English**

> [!IMPORTANT]
> **If something does not work, please report it from inside the app.**
> **About** → **Send feedback** → **Send without signing in** opens a form with your device details and the log filled in. It is best sent right after the problem. The form is in Korean, but you can answer in English.
>
> <img src="app/guide/about.png" width="640" alt="The About page in Korean. The button Send without signing in is under Send feedback.">
>
> **With only a comment and no such report, a problem can most likely not be solved, as there is no log.** If the app does not open, use the [form](<https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform>) and give the name of your device and the Android version.
>
> A simple "it works" helps a lot, too. I only have four devices to test on.

An app that makes new frames between the frames on the screen of an Android device. A 30 fps game is shown at 60 fps, a 60 fps game at 120 fps. It also works for video, such as YouTube. No root needed.

[**Download**](../../releases/latest) · [Install](#install) · [Use](#use) · [Problems](#feedback-and-problems) · [Changes](CHANGELOG.md) (Korean)

![First page of the app](app/guide/app.png)

This is one person's project. The current version is **0.25**, with engine **6** in it. It may not work on every device.

The app and the installer are in English unless the system is set to Korean. The manual and most documents are in Korean. If this page and the [Korean README](README.md) differ, the Korean one is newer.

## Recent changes
### Engine 6 (2026-12-31)
Fixed repeated addition of the same occlusion cost across motion refinement passes, which could turn valid motion into a stationary vector. Press **Check for updates** in app 0.24 or 0.25.

### Engine 5 (2026-12-31)
It is inside 0.25. If you already have the app, press **Check for updates**; the app is not installed again.

- **Things that change their shape while they move**, like a butterfly beating its wings, vanish less often. This was a rare problem.
- Two new switches in the Lab. **Sharper drawing** makes interpolated pictures less soft, and **Closer search for small pictures** follows small things better in pictures of up to 720p. Both use more GPU time and are off at first.

### Engine 3 (2026-12-28)
- **Fewer loose pieces and thin lines** around moving things. You told us there were more of them than in 0.23.
- Bright thin things are wiped away less when the camera turns fast.
- It uses a little more GPU time (0.3 to 0.5 ms per frame on the Retroid Pocket Duo).

### App 0.25 (2026-12-27)
- **Check for updates** failed now and then. It now tries once more by itself when there is no answer, and says why if that fails, too.
- Feedback now also says **which engine** you use.

### Engine 2 (2026-12-27)
- **Fewer dark spots.** They used to flicker behind smoke and fire in 30 fps games.
- **Logos or parts of the screen that appear at once or fade** no longer break up into black.
- **No more black screen in a browser's secret mode.** Such windows are not interpolated and are shown as they are. This does not work on Android 13.

### App 0.24 (2026-12-26)
- **The app and the engine are separate.** The app connects to the device and shows the settings. Everything that interpolates, and every feature, is in one engine file (`frame-interpolation.dll`). When quality or features change, only the engine is downloaded, and you can go back if you do not like it.
- **One way of interpolating.** The new method from the Lab is now the only one, so there is less to choose.
- **Engines of your own.** Change the source, build just the engine and put it in.

An engine is already inside the app. **You do not need to download the DLL separately.** All details are in the [changes](CHANGELOG.md) (Korean).

## Install
> **AYN and Retroid devices:** there is a [separate edition, 0.4](https://github.com/qoqoqi/android-frame-interpolation/releases/tag/app-0.4-ayn), that connects with one button, without a PC or registration. It is still a trial. The ordinary app below works on them too.

### What you need
- A 64-bit ARM device with Android 12 or newer
- A 120 Hz screen to see 60 fps games at 120 fps
- A Windows 10 or 11 PC, or Wi-Fi to install without one

### With a PC
1. Download the `zip` from [Releases](../../releases/latest) and unpack all of it.
2. Turn on **USB debugging** on the device and connect it to the PC.
3. Run `프레임보간 설치도구.exe` (the installer) and press **Install**. If "Windows protected your PC" comes up, press **More info** → **Run anyway**. The program is not signed.
4. Then press **Register**, and allow both windows that come up on the device, with **Always allow** ticked. Once registered, the device connects without the PC after a restart.

### Without a PC
1. In the browser of the device, download `frame-interpolation-<version>.apk` from [Releases](../../releases/latest) and install it.
2. In the app, press **Register on this device**. If a setting is missing, the app opens the right page.
3. Press **Open settings and enter the code**, then open **Pair device with pairing code** under Wireless debugging.
4. **Stay on that page** and type the 6-digit code into **Enter code** in the app's notification at the top. You are done when it says the device is registered.

![Entering the pairing code in the notification](app/guide/notice.png)

### Once registered
- The app connects by itself over Wi-Fi after a restart or a lost connection. To do so it turns on **Wireless debugging** for a few seconds and off again.
- On a new Wi-Fi network Android asks for permission. Tick **Always allow on this network**. On public Wi-Fi with many strangers it is safer not to allow it.
- Android may remove a registration after 7 days. Go to **Connection** → **Registration lifetime**, open the developer options and turn on **Disable adb authorization timeout**.
- To stop, press **Connection** → **Unregister**.

You can also use it without registering. Then you have to plug in USB and press **Connect over USB now** in the installer each time the connection is lost.

### Updating
| You have | What to do |
|---|---|
| 0.18 to 0.24 | **Check for updates** → **Update now** in the app. Settings and registration are kept. If 0.24 says "Could not check", press it once or twice more. |
| 0.17 or older | Download the new `zip` and press **Install** in its installer. Older installers cannot register. |
| The beta app | 0.6 was the last beta. Install the ordinary app and remove the beta. Settings and registration do not carry over. |

Since 0.24, **Check for updates** looks for a new app and a new engine together. A new engine is put in at once, without an install window, and you can go back under **About**.

## Use
1. Pick your games under **Choose games** and press **Chosen games**. To use it in other apps such as YouTube, press **Always on**.
2. It starts a second or two after the game opens and stops when you leave.
3. The **frame rate window** over the game shows the fps. Drag it where you like.

Leave the settings as they are at first. These are the times to change something:

| When | Change | Note |
|---|---|---|
| Controls feel late | Picture → **Low latency** | Only helps 60 fps games on a 120 Hz screen. May be less smooth now and then. |
| The frame rate does not double | Picture → **Reduced size** | The picture gets a little softer and the GPU load drops a lot. |
| The picture stutters now and then | Picture → **Stability** | A little more latency. |
| You want a 30 fps game at 120 fps | Lab → **30 fps games to 120 fps** | Controls respond about 8 ms later. |
| The device gets too hot | Home → **Keep 120 Hz** off | Lets the system go down to 60 Hz when hot. 60 fps games are not interpolated meanwhile. |
| No interpolation in secret mode | Nothing | Windows that may not be captured cannot be interpolated, so they are shown as they are. On Android 13 they may be black: use an ordinary tab or turn interpolation off. |
| The wallpaper is black after a game | Picture → **Hide the gesture bar** off | Reported now and then on the AYN Odin3 (#30). |

## Good to know
- **It adds latency.** The app has to wait for the next frame, so the picture is about 30 to 40 ms late (measured with 0.17 on the Duo, 60→120 fps). It does not suit fighting or rhythm games.
- **Some things smear or break up:** the edges of fast objects, very thin objects, and the same pattern repeating closely, such as wire mesh or tiles. In 30 fps games the picture may look warped when the camera turns very fast.
- **It helps less when a game uses nearly all of the GPU.** In a test with the GPU at 90 % and an uneven frame rate, the result was at times slower than the source. Turn on **Reduced size** or lower the graphics settings of the game.
- **Battery use and heat may go up.** How much has not been measured.
- **Better not use it in online games.** Depending on their rules you could be penalised.
- Some banking apps and games may refuse to run while USB debugging is on.

## Devices tested
Checked on 2026-12-26 while making 0.24. **This was done with moving test pictures and YouTube. Real games have not been checked enough yet.**

| Device | Android | 60→120 fps | 30→60 fps |
|---|---|---|---|
| Retroid Pocket Nova | 13 | works | works |
| Retroid Pocket Duo | 16 | works | works |
| AYN Odin3 | 15 | works | works |
| Lenovo tablet TB324ZC | 16 | works | works |

The Odin3 result comes from a test edition for AYN and Retroid, built from the same engine source.

- **Engine 5** was checked in app 0.25 on the Nova, the Duo and the Odin3 with test clips (60→120 and 30→60 fps) and both new switches. Real games have not been checked yet.
- **Engine 3** was only checked with test clips (60→120 and 30→60 fps) on the Duo, in the edition for AYN and Retroid. The picture was compared on a PC with game footage; real games have not been checked yet.
- **Engine 2** was checked on the Duo with a test clip (30→60 fps), and the logo fix on the Odin3 with the opening of a 30 fps game, in the edition for AYN and Retroid. On the Lenovo tablet it was downloaded as an update and started; it has not been checked on the Nova.
- **Long use:** two hours on the Nova with test pictures, with version 0.2 of that edition. It did not stop, and memory use did not keep growing.

All four are Snapdragon (Adreno) devices. GPUs of other makers have not been tested. Devices confirmed by users are listed in the [Korean README](README.md#사용자가-확인한-기기).

## The engine and the DLL
You normally do not need to know this.

- **Going back:** if a new engine keeps stopping, the app returns to the one before by itself. If only the picture looks wrong, go back yourself under **About**.
- **Trial engines:** with **Lab** → **Offer trial engines too** on, the app also offers engines that are not out for everyone yet. [Details](docs/ENGINE_PACK.md) (Korean)
- **Custom engines:** turn on **Lab** → **Allow custom engines** and put in the DLL. An engine reads the screen and runs with the same rights as adb, so do not put in one from somebody you do not trust. [How to](docs/CUSTOM_ENGINE.md) (Korean)
- **In emulators (experimental):** the same DLL can be used in apps that ask for a `Lossless.dll`, such as Eden, Skull RF and GameNative. Turn this app's interpolation off then. [What fits and what was checked](docs/DROPIN.md) (Korean)

### How it interpolates
It compares two frames in a row, finds where things moved and makes the picture in between. It does not use a neural network.

Against the usual method up to 0.23, quality (PSNR) on a PC with footage of five games went from 28.2 to 29.2 dB. GPU time for one interpolation with test patterns went from 4.34 to 3.03 ms on the Duo and from 2.80 to 2.11 ms on the Nova. These were measured with the 0.20.1 beta and are not comparisons in real games. [Details](docs/QUALITY_SEARCH.md) (Korean)

## Permissions and privacy
- **The picture is only processed on the device.** It is not stored or sent. The app uses adb (USB debugging) rights to read the screen and to show the interpolated picture.
- **Registering gives the app a powerful key.** It can do everything adb can do, and the app may change system settings. If the app were ever compromised, this key would be too, so keep that in mind. Registering is optional and can be undone.
- **It does not go online by itself.** It looks at this repository only when you press **Check for updates**. No device details are sent, but GitHub sees your IP address, as with any website. The installer on the PC checks once when it starts.
- **Feedback only leaves when you send it.** **Send without signing in** shows you the content first. **Open** opens a Google form with it filled in, and it only counts as an answer when you press **Submit**. Only the maker sees the answers. From answers that agree to it, the device name, chip, versions and result go into the public list.

More in [How it works](docs/HOW_IT_WORKS.md#권한) (Korean).

## Feedback and problems
| Situation | What to do |
|---|---|
| The app opens | **About** → **Send without signing in** (form) or **Report on GitHub** (issue). The diagnostics are filled in. |
| Installing or registering fails | Press **Copy log** at the bottom of the installer and paste it into an [issue](../../issues/new?template=problem.yml) or the [form](<https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform>). |
| The app does not open | Write the device, the Android version and what goes wrong into the [form](<https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform>). |

Anyone can read issues, so look over the content before posting.

### What the report contains
Device and screen, app settings, connection state, interpolation figures and recent errors. **Never screen content, game names, Wi-Fi names and addresses, serial numbers, accounts or keys.** [Every item and why it is needed](docs/DIAGNOSTICS.md#what-the-report-contains)

## Source
| Folder | Content |
|---|---|
| [`motion`](motion) | Motion search and synthesis: the execution plan and GLSL shaders |
| [`engine`](engine) | Runs the plan with Vulkan and puts the result on the screen |
| [`live`](live) | Screen mirroring, frame pacing, settings and features, keeping 120 Hz |
| [`app`](app) | The Android app, the broker, making the engine DLL, the Windows installer and the manual |
| [`tools`](tools) | Tests and measuring tools, shaders for emulators |

Code comments are in English. The documents are in Korean: [how it works](docs/HOW_IT_WORKS.md), [building](docs/BUILD.md), [the engine file](docs/ENGINE_PACK.md), [measuring frames on a device](docs/FRAME_PROBE.md), [roadmap to 1.0](docs/ROADMAP.md).

## Credits
The overall structure of the engine is informed by [MAKO FG](https://github.com/eugeniosegala/MAKO): its public documents, and the names and call order of functions and stages seen by decompiling its closed runtime. The design came after that.

The code and shaders here are newly written. No code, shaders or models of MAKO or other frame generation products are included. This project is not affiliated with or endorsed by the author of MAKO.

## License
[GPL-3.0-or-later](LICENSE) with an [attribution exception](LICENSE-EXCEPTION.md). You may change it freely and ship it in a custom ROM. **Credit the project and say that you changed it**, and you need not publish your source. Other software used here is listed in [THIRD_PARTY.md](THIRD_PARTY.md).
