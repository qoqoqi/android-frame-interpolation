# Duo SKULL 3DS에서 네이티브 배율과 NPU 4배 비교

마리오 카트 7의 캐릭터 선택 화면에서 요시와 카트가 회전하는 장면을 비교했다. **이 장면은 네이티브 2배를 권장한다.** 네이티브 4배에 가까운 윤곽을 원한다면 2배가 현재 SR 모델보다 유리하다. 4배에서도 게임 속도가 유지돼 GPU 부하를 외부 처리로 옮길 이유가 작았다. 레이스, 다른 게임, 장시간 발열 조건은 미검증이다.

## 실시간 결과

각 조건 두 번의 평균. 괄호는 각 실행의 USB 입력 전력이다.

| 조건 | SKULL GPU ms/VBlank (점유율) | SR Vulkan ms/출력 | USB W | 게임 VBlank/s | 상단 표시 FPS |
|---|---:|---:|---:|---:|---:|
| 1배 | 0.54 (3%) | — | 2.64 (2.61, 2.66) | 60.19 | 116.42 |
| 2배 | 0.94 (6%) | — | 2.95 (2.98, 2.92) | 60.20 | 115.39 |
| 4배 | 2.59 (15.8%) | — | 3.14 (3.10, 3.18) | 60.18 | 111.95 |
| 1배 + NPU 4배 표시 | 0.57 (3%) | 0.71 | 3.62 (3.66, 3.57) | 60.13 | 59.67 |
| 대조군 1배 + NPU 계산만 | 0.55 (3%) | 0.62 | 2.92 (2.95, 2.89) | 60.17 | 116.06 |

- SKULL 내장 보간은 모든 조건에서 켰다. 게임은 약 60 VBlank/s, SKULL 상단 제출은 약 120 FPS다. 고유 게임 프레임 수는 측정하지 않았다. SurfaceFlinger의 실제 표시 시각 두 번째 열을 중복 제거하고 마지막 11초의 간격으로 계산했다. 네이티브와 대조군은 게임 레이어, SR 표시는 복원 레이어를 측정했다. **SR은 입력 샘플링을 60으로 제한**했다. 59.67은 이 구성의 표시 결과이며 NPU 처리 한계나 게임 속도 저하로 해석할 수 없다.
- 1배 화면을 앱 레이어에서 미러링하고 426×240으로 읽어 QNN HTP와 Vulkan으로 1704×960을 생성했다. 입력은 에뮬레이터 내부 원본과 다를 수 있다. AHB 공유는 추론 경계에 적용했다. 외부 경로는 ImageReader, RGB 변환, 파이프, 표시 시 CPU RGBA 복사와 Surface 합성까지 포함한다. 계산만 하는 경우 원래 SKULL 화면이 보인다. 표시군은 별도 세션에서 측정해 약 0.70 W 차이를 특정 복사 한 단계에 귀속할 수 없다.
- SKULL Host GPU 로그의 마지막 두 정상 300 VBlank 구간은 복사 제외다. SR은 Vulkan 전처리와 복원 dispatch의 GPU timestamp 차이를 더했다. 기기 전체 GPU busy 카운터는 값이 고정되어 제외했다. 분모가 다른 두 열은 합산하지 않는다.
- 두 화면을 켜고 완충 상태에서 USB 전압×전류 48회 평균을 사용했다. 배터리 전류 실행 평균은 약 −3~−9 mA였다. 시스템 전체 입력 전력이며 배터리 지속 시간으로 환산하지 않았다. 짧은 2회 측정으로 소수점 차이의 통계적 유의성을 주장하지 않는다.
- 순서는 a1 n1 b1 c1 c2 b2 n2 a2, 이후 d4 d6이다. d1~3과 d5는 런처 전환으로 폐기했다. 표시 시작 뒤 SKULL을 다시 전면으로 가져오고 게임 화면과 로그 진행을 확인했다. 시험 후 원래 4배 설정으로 복원했다.

## 독립 캡처 화질

| 방식 | RGB MAE ↓ | 윤곽 MAE ↓ | PSNR dB ↑ |
|---|---:|---:|---:|
| 1배 bicubic | 5.476 | 21.603 | 25.92 |
| 2배 bicubic | 3.483 | 15.658 | 28.66 |
| 4배 기준 | 0 | 0 | — |
| 동일 1배 입력 + Duo NPU 4배 | 5.598 | 22.454 | 25.50 |

배율별 10초씩 별도로 캡처했다. 동일 게임 틱을 고정하지 못해 4배 41장 각각에 대해 1배와 2배에서 160×90 축소 후 중앙부를 흐린 RGB 거리로 가장 가까운 자세를 찾았다. SR 결과는 매칭에 사용하지 않았다. 두 거리 모두 2 이하인 27장을 사후 선택했다. 3 이하는 28장, 전체 41장에서도 윤곽 오차 순위는 동일했다. 전체 윤곽 MAE는 1배 29.78, 2배 23.30, SR 30.63이었다.

426×240과 852×480은 bicubic으로, 1706×960 기준은 면적 보간으로 1704×960에 맞췄다. 중앙 [512,1192) × [480,900) 영역에서 기준 밝기의 3×3 최대·최소 차이 24 이상을 윤곽으로 삼았다. 4배 자체도 완전한 정답 영상은 아니다. 이 결과는 같은 자세에 가까운 복원 버퍼의 유사도이며 패널 최종 출력, 움직임 중 깜빡임, 주관적 선명도는 별도 평가가 필요하다.

## 재현

[기존 SR4 Vulkan 환경](SR4_VK.md)의 모델, 두 SPIR-V, QNN 라이브러리와 sr4 실행 파일을 사용한다. 저장소 루트에서 Android 35 SDK와 NDK clang으로 추가 도구를 만든다.

~~~sh
mkdir -p "$OUT/classes" "$OUT/dex"
javac -source 17 -target 17 -cp "$ANDROID_JAR" -d "$OUT/classes" live/Live.java live/java/ServerJars.java tools/upscale/Scene.java
d8 --lib "$ANDROID_JAR" --min-api 31 --output "$OUT/dex" $(find "$OUT/classes" -name '*.class')
cp "$OUT/dex/classes.dex" "$OUT/live.dex"
"$CLANG" --target=aarch64-linux-android31 -O3 -DSR_VK -shared -fPIC tools/upscale/scene_display.c -landroid -lvulkan -ldl -lm -o "$OUT/scene.so"
~~~

기기의 같은 작업 폴더에 live.dex, scene.so, sample.sh와 SR4 파일을 놓고 LD_LIBRARY_PATH와 ADSP_LIBRARY_PATH를 QNN 경로로 지정한다. Duo 상단 1920×1080과 SKULL 전용 셸 실험이다. 같은 장면을 유지하고 각 배율을 수동으로 맞춘다.

1. 기기에서 각 배율별로 CLASSPATH=./live.dex app_process / Scene save 240 을 실행한다. 2배와 4배는 각각 480, 960을 쓴다. scene*.rgb를 PC 작업 폴더로 가져온다.
2. PC에서 python tools/upscale/scene_quality.py DIR match 실행 후 matched.rgb를 기기에 복사해 ./sr4 sr4.bin matched.rgb restored.rgb 를 실행한다. restored.rgb를 가져와 같은 Python 명령의 match를 score로 바꾼다.
3. 기기에서 sh sample.sh a1 형태로 실행한다. a/b/c는 1/2/4배, n/d는 1배에서 계산만/실제 표시다. d는 SKULL을 다시 전면에 띄운다. 화면 전환, 정지, 로그 누락이 있는 실행은 제외한다.
4. 태그별 txt와 n/d의 csv를 DIR에 가져와 python tools/upscale/scene_report.py DIR a1 n1 b1 c1 c2 b2 n2 a2 d4 d6 을 실행한다. 게임 영상은 배포하지 않는다.

[실행별 수치](../tools/upscale/scene_runs.csv) · [전력 표본](../tools/upscale/scene_power.csv) · [자세별 점수](../tools/upscale/scene_quality.csv)
