# Duo 실험 · 게임 영상 학습과 AHB 직접 출력

## 학습 효과

이전 [합성 도형 AA](SKULL_AA.md)와 같은 4→16→16→4 구조다. 기존 게임플레이 자료의 학습용 영상 4개에서 각 24장씩 뽑았다. 1704×960 영상의 96×96 패치에 2×2 위상 중 하나를 선택하고 면적 평균을 일부 섞어 2배 입력을 모사했다. 852×480에서 밝기 보정량을 예측한다. 최적화 대상은 bicubic으로 다시 확대한 영상과 고해상도 기준의 평균 절대 오차와 평균 제곱 오차다. 이때 테두리를 제외했다. 게임 영상으로 학습했지만 특정 ROM의 동일 틱 2배·4배 렌더 쌍을 확보한 것은 아니다.

훈련에 쓰지 않은 별도 게임 영상 4개의 512개 패치에서 밝기 MAE는 1.9931에서 1.9884로 변했다. 아래 실기 평가는 학습과 별도로 SKULL 3DS 마리오 카트 7 요시 선택 장면을 새로 캡처했다.

| 실기 처리 방식 | RGB MAE ↓ | 윤곽 MAE ↓ | PSNR dB ↑ | 2배 입력 대비 평균 픽셀 변화 |
|---|---:|---:|---:|---:|
| 네이티브 2배 | 3.824 | 16.495 | 27.952 | 0 |
| 2배 + 이전 합성 도형 모델 | 3.971 | 17.001 | 28.108 | 1.824 |
| 2배 + 게임 학습 모델 | 3.812 | 16.457 | 27.988 | 0.265 |
| 네이티브 4배 | 기준 | 기준 | 기준 | — |

4배 41장에 대해 2배 251장 중 가까운 자세를 골랐다. [이전과 동일한 기준](SKULL_SCENE.md)으로 거리 2 이하 33쌍에서 중앙 캐릭터와 차량 영역을 채점했다. 41장 전체의 윤곽 MAE도 각각 24.481, 24.731, 24.412였다. 두 모델에는 동일한 입력을 썼다. 새 모델은 이전 모델보다 윤곽 오차가 3.2% 작지만 PSNR은 0.12 dB 낮다. 2배 대비 윤곽 오차 감소는 0.23%다. 평균 변화량 자체가 작아 육안 개선이나 움직이는 계단 현상 완화로 판단하기 어렵다. 게임 틱을 고정하지 못했고 4배 자체도 정답 영상은 아니다. [프레임별 수치](../tools/upscale/direct_quality.csv)

## AHB 공유 범위

~~~text
SKULL 상단 앱 레이어 → SurfaceFlinger 미러 → ImageReader RGBA AHB
 → Vulkan texelFetch → 밝기 4채널 AHB → QNN HTP
 → 보정량 4채널 AHB → Vulkan imageStore → ImageWriter RGBA AHB
 → 같은 출력 Image를 queueInputImage → SurfaceControl 레이어
~~~

- 직접 경로에서 Java는 픽셀 평면을 읽지 않는다. JNI는 입출력 HardwareBuffer를 참조한다. 852×480 RGBA8 이미지를 Vulkan 전용 메모리 할당으로 가져오고 버퍼 ID별로 캐시한다. 출력은 ImageWriter가 표시 Surface에서 얻은 이미지다. 별도 RGB 중간 버퍼나 CPU RGBA 재포장, 최종 blit은 없다.
- QNN 공유 텐서 두 개는 DMA 등록용 주소를 매핑하지만 CPU가 픽셀을 복사하지 않는다. 실기에서 입력 usage 0x300, 출력 0xb00과 Vulkan RGBA8 UNORM을 확인했다. 실제 미러 합성, 드라이버 내부 동작, 디스플레이 하드웨어의 추가 복사까지 배제할 수는 없다. SKULL 자체의 렌더 타깃을 직접 가져오지는 않는다.
- 입력과 출력 획득 펜스를 기다리고 외부 큐와 Vulkan 간 소유권을 넘긴다. Vulkan 전처리 완료, 동기 graphExecute, Vulkan 복원과 소유권 반환 완료 순서다. 그 뒤에만 입력을 닫고 같은 출력 이미지를 큐에 넣는다. CPU가 완료를 기다리므로 완전 비동기 처리나 입력 지연 단축을 의미하지 않는다. 단일 스트림, 고정 해상도, 방향당 최대 16개 버퍼인 실험 도구다.
- 화질 검증 전용 direct_replay는 파일 I/O를 위해 CPU 잠금이 가능한 별도 AHB를 만든다. 이 코드와 실시간 direct.so는 분리되어 있다. 같은 셰이더와 QNN 가중치로 41장을 처리해 직접 경로와 기존 복사 경로의 RGB 50,302,080바이트가 일치했다. SHA-256은 a446ec59f79d059af52be026166706acdd0dd4252056b5d04efb308a1b45bd67이다. 최종 패널 캡처의 동일성을 시험한 것은 아니다.

## 실시간 비교

모든 AA 행은 새 game.bin을 쓴다. 기존 복사 경로는 ImageReader의 RGBA를 Java에서 RGB로 바꿔 파이프로 보내고, 출력은 NEON으로 RGBA를 만들어 표시한다. AHB 직접 경로는 입출력을 함께 바꿨으므로 최종 출력만의 절감량을 분리할 수 없다.

| 조건 | SKULL GPU ms/VBlank (점유율) | Vulkan ms/장 | HTP ms | 처리 ms | USB W (두 실행) | 표시 FPS |
|---|---:|---:|---:|---:|---:|---:|
| 네이티브 2배 | 0.94 (6%) | — | — | — | 3.02 (3.11, 2.94) | 115.46 |
| 네이티브 4배 | 2.60 (15.8%) | — | — | — | 3.15 (3.03, 3.26) | 111.89 |
| 2배 AA 복사 120 | 1.05 (6%) | 0.34 | 1.25 | 2.75 | 3.95 (3.92, 3.98) | 115.62 |
| 2배 AA 직접 120 | 0.99 (6%) | 0.43 | 1.37 | 3.11 | 3.50 (3.52, 3.49) | 116.53 |
| 2배 AA 복사 60 | 1.01 (6%) | 0.32 | 1.38 | 3.03 | 3.55 (3.36, 3.74) | 60.00 |
| 2배 AA 직접 60 | 0.98 (6%) | 0.45 | 1.43 | 3.23 | 3.38 (3.40, 3.36) | 59.98 |

### 결론

120 목표에서 직접 경로는 복사 경로보다 기기 전체 USB 입력이 0.45 W(11.4%) 작았다. 네이티브 2배보다는 0.48 W, 4배보다는 0.36 W 더 썼다. 60 제한에서는 0.17 W 감소했지만 복사 경로 두 실행의 차이보다 작다. 처리 구간이 빨라지지는 않았다. 게임 학습 모델의 화질 이득이 작아 기본 적용은 보류하고 직접 출력 경로는 후속 실험에 재사용할 가치가 있다.

- [실행별 데이터](../tools/upscale/direct_runs.csv)와 [USB·배터리 표본](../tools/upscale/direct_power.csv)은 각 조건 2회다. c1 b1 g1 f1 f2 g2 b2 h1 e1 e2 h2 c2 순서다. 초기 g0는 다른 메뉴에서 실행한 동작 확인용이라 제외했다. e1 마지막 로그 한 줄은 기록 중 잘려서 기기의 같은 시각 원문으로 복구했다. 화면 확인을 위한 간헐적 스크린샷이 일부 구간에 포함됐다. 장시간 발열, 레이스 부하, 통계적 유의성은 미검증이다.
- 듀오 두 화면을 켜고 완충 상태에서 실행마다 USB 전압×전류 48회 평균을 냈다. 배터리 전류의 실행별 평균은 약 −2~−11 mA였다. NPU 자체 소비나 배터리 사용시간으로 해석할 수 없다.
- SKULL 내장 보간은 유지했다. 게임은 모든 조건에서 약 60 VBlank/s, SKULL 제출은 약 120 FPS다. SurfaceFlinger 표시 시각을 중복 제거해 마지막 11초를 계산했다. 네이티브는 상단 게임 레이어, AA는 표시 레이어를 썼다. 프레임 고유성, 입력 지연은 측정하지 않았다.
- SKULL GPU는 복사를 제외한 마지막 두 정상 300 VBlank 구간이다. 별도 Vulkan 열은 두 dispatch의 timestamp 합이며 전체 GPU 사용률은 확인하지 못했다. 분모가 다른 두 수치는 합산하지 않는다. HTP와 처리 시간은 각 실행 중앙값의 평균이다. 처리 구간은 Vulkan 전처리 제출부터 복원 완료까지이며 큐 대기와 HTP 실행을 포함한다. 5~18초 구간에서 집계했다. 버퍼 획득, 명령 녹화, Java 복사와 파이프, 최종 표시 대기는 제외된다.

## 재현

1. [QNN 런타임](SR4.md)과 [SKULL 환경](SKULL_SCENE.md)을 준비한다. PC에서 선택적으로 python tools/upscale/train_game.py CLIPS OUTPUT.bin 을 실행한다. CUDA PyTorch와 기존 replay.py에서 지정한 영상 8개가 필요하다. 재현 측정은 저장소의 game.bin을 쓴다.
2. 빈 OUT, Android 35 ANDROID_JAR, NDK clang 경로 CLANG을 환경 변수로 설정한다. d8, glslang, spirv-val을 PATH에 두고 저장소 루트에서 sh tools/upscale/build_direct.sh 를 실행한다. 실기 측정은 Windows에서 해당 컴파일 명령을 개별 실행했다. 직접 경로는 API 33 이상을 요구한다.
3. OUT의 실행 파일, so, spv, bin, live.dex, sample.sh를 기기 전용 작업 디렉터리에 둔다. aa.bin과 game.bin은 같은 새 가중치여야 하고 old.bin은 기존 모델이다. chmod 755 aa direct_replay 실행 후 QNN 라이브러리 경로를 설정한다.
4. [기존 2배·4배 캡처](SKULL_AA.md)와 aa_quality.py DIR match로 in.rgb를 만든다. 기기에서 ./direct_replay, ./aa old.bin in.rgb out.rgb, ./aa game.bin in.rgb staged.rgb 를 실행한다. direct.rgb, out.rgb, staged.rgb를 DIR로 복사하고 python tools/upscale/aa_quality.py DIR direct 로 비교한다. 원본 게임 영상은 포함하지 않는다.
5. 기기에서 배율을 맞추고 sh sample.sh TAG 로 실행한다. b/c는 네이티브 2배/4배, f/e는 2배 복사 120/60, g/h는 2배 직접 120/60이다. 태그별 txt와 AA csv를 DIR에 복사해 python tools/upscale/scene_report.py DIR c1 b1 g1 f1 f2 g2 b2 h1 e1 e2 h2 c2 로 집계한다. 공개된 자세별 결과는 python tools/upscale/aa_quality.py tools/upscale direct-report 로 확인한다.
