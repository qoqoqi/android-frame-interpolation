# Duo · SKULL 3DS 네이티브 2배와 NPU 안티앨리어싱

**현재 모델의 기본 적용은 보류한다.** 마리오 카트 7의 요시 선택 화면에서 2배 + AA는 네이티브 2배보다 PSNR이 0.16 dB 높았지만 4배 기준 윤곽 오차는 2.9% 더 컸다. 외부 AA를 120 FPS 목표로 표시하면 2배 대비 USB 입력이 약 0.94 W 늘었다. 앱의 보간 엔진과 설정에는 변경이 없다.

## 동일 장면에서 다시 측정한 결과

| 모드 | SKULL GPU ms/VBlank (점유율) | 추가 Vulkan ms/장 | USB 입력 W (두 실행) | 게임 VBlank/s | 상단 표시 FPS |
|---|---:|---:|---:|---:|---:|
| 네이티브 2배 | 0.94 (6%) | — | 2.96 (2.91, 3.02) | 60.24 | 115.12 |
| 네이티브 4배 | 2.58 (15.5%) | — | 3.40 (3.38, 3.42) | 60.18 | 110.40 |
| 2배 + AA, 120 목표 | 1.05 (6%) | 0.34 | 3.90 (3.98, 3.81) | 60.21 | 117.34 |
| 2배 + AA, 60 제한 | 1.01 (6%) | 0.32 | 3.57 (3.50, 3.63) | 60.19 | 60.01 |

두 실행의 평균이다. [실행별 수치](../tools/upscale/aa_runs.csv)와 [전력 표본](../tools/upscale/aa_power.csv)을 함께 제공한다.

- SKULL 내장 보간을 계속 켰다. 모든 조건에서 게임은 약 60 VBlank/s, SKULL 상단 제출은 약 120 FPS였다. 상단 표시 FPS는 SurfaceFlinger 실제 표시 시각의 중복을 제거하고 마지막 11초 구간의 간격으로 계산했다. 네이티브는 게임 레이어, AA는 별도 출력 레이어다. 같은 게임 프레임을 다시 표시할 수 있어서 AA의 117.34를 고유 프레임 증가나 지연 개선으로 해석할 수 없다.
- SKULL Host GPU는 마지막 두 정상 300 VBlank 구간의 복사 제외 시간이다. Vulkan은 AA 입출력 dispatch의 GPU 타임스탬프 합이다. 분모가 달라 합산하지 않는다. 장치 전체 GPU 점유율은 확인하지 못했다.
- AA 120 목표에서 두 실행 모두 QNN graphExecute 중앙값 1.25 ms, p95 1.58 ms였다. 전처리부터 복원까지 중앙값 2.76 ms, p95 3.77~3.86 ms였다. 60 제한에서는 각각 중앙값 약 1.40 ms, 3.06 ms였다. 첫 처리 후 5~18초 구간이다. 캡처, Java 파이프, 최종 CPU 복사와 표시 대기는 이 시간에서 제외된다. 입력부터 표시까지의 지연은 미측정이다.
- 배터리 92%, AC 연결, 두 패널을 켜고 USB 전류×전압 48회씩 측정했다. 실행별 평균 배터리 전류는 약 −3.6~−8.6 mA다. USB 입력에는 캡처, 미러링, 추론, CPU 복사, 화면 합성과 기기 전체 소비가 포함된다. 추가 전력 중 NPU 몫은 분리할 수 없다.
- 순서는 c1 b1 e2 e3 f1 f2 b2 c2였다. 최초 e1은 852픽셀 행의 마지막 4픽셀을 NEON 루프가 누락해 화면이 밀렸다. 남은 픽셀을 별도로 복사하도록 고친 후 화면을 확인하고 e1은 제외했다. AA 레이어를 만들 때 런처가 앞으로 오는 경우가 있어 SKULL을 다시 전면에 띄우고 로그 진행을 확인했다. 측정 후 원래 4배 설정으로 복구했다. 레이스와 장시간 발열은 시험하지 않았다.

## 화질과 모델 검증

| 4배 기준, 가까운 자세 33쌍 | RGB MAE ↓ | 윤곽 MAE ↓ | PSNR dB ↑ |
|---|---:|---:|---:|
| 2배 | 3.505 | 15.443 | 28.915 |
| 같은 2배 + AA | 3.638 | 15.891 | 29.071 |
| 4배 기준 | 0 | 0 | — |

[기존 비교](SKULL_SCENE.md)의 중앙 캐릭터 영역, 윤곽 기준, 리사이즈 방식을 유지했다. 4배 41장마다 2배 250장에서 흐린 축소 영상의 밝기·색상 차이가 가장 작은 자세를 골랐다. 기존 거리 문턱 2 이하가 33장이었다. 같은 2배 프레임을 Duo에서 다시 처리해 AA 전후를 비교했다. 41장 전체에서도 윤곽 MAE가 24.66에서 24.87로, PSNR은 25.99에서 26.14 dB로 바뀌었다. [자세별 수치](../tools/upscale/aa_quality.csv)

PSNR은 큰 오차에 민감하다. 일부 큰 오차가 줄어도 평균 절대 오차는 늘 수 있다. 게임 틱을 고정하지 못했고 4배 화면도 완전한 정답은 아니다. 복원 버퍼의 정지 화질을 비교했으며 움직임 중 계단 깜빡임이나 패널 최종 화질은 별도로 측정해야 한다.

- 852×480 RGB를 유지한다. Vulkan이 2×2 픽셀의 밝기를 네 채널에 순서대로 담는다. 426×240×4 텐서는 모든 입력 위치를 보존한다. QNN HTP의 3×3 합성곱 세 층(4→16→16→4)이 부호 있는 밝기 보정량을 예측한다. Vulkan이 원래 위치의 RGB에 더하고 포화 처리한다. 바깥 6픽셀은 원본을 유지한다.
- 학습은 합성 도형의 점 샘플과 4×4 면적 평균 쌍을 사용했다. 게임 데이터는 학습에 사용하지 않았다. 양자화 가중치는 aa.bin에 포함했다. 동일 가중치의 CPU 기준과 실기 41장 사이 채널당 MAE는 0.118/255, 최대 차이는 2/255였다. 테두리 변화는 없었다.
- AHB 공유는 Vulkan과 HTP 사이에 적용했다. Java ImageReader와 파이프, RGB→RGBA 복사, 독립 표시 레이어가 남는다. 이 실험은 SKULL 보간 이후의 화면을 처리한다. 앱의 모션 탐색과 병렬로 동작하는 버전은 아니다.

## 재현

[SKULL 실험 환경](SKULL_SCENE.md)의 SDK, NDK, QNN 2.53, live.dex 빌드 절차를 사용한다. 같은 이름의 SPIR-V 파일을 쓰므로 SR4와 별도의 빈 디렉터리를 준비한다. 저장소 루트에서 실행한다.

~~~sh
# 학습은 선택 사항이며 CUDA PyTorch가 필요하다. 실기 검증은 저장소의 aa.bin을 사용했다.
# python tools/upscale/train_aa.py "$OUT/aa.bin"
for op in prepare restore; do
  glslang -V "-D$op" tools/upscale/aa.comp -o "$OUT/$op.spv"
  spirv-val "$OUT/$op.spv"
done
"$CLANG" --target=aarch64-linux-android31 -O3 -DSR_VK -DSCENE_AA tools/upscale/sr4.c -landroid -lvulkan -ldl -lm -o "$OUT/aa"
"$CLANG" --target=aarch64-linux-android31 -O3 -DSR_VK -DSCENE_AA -shared -fPIC tools/upscale/scene_display.c -landroid -lvulkan -ldl -lm -o "$OUT/aa.so"
~~~

1. 기기 실험 폴더에 aa, aa.so, aa.bin, prepare.spv, restore.spv, live.dex, sample.sh를 둔다. chmod 755 aa 실행 후 QNN 환경 변수를 설정한다.
2. 2배와 4배에서 각각 CLASSPATH=./live.dex app_process / Scene save 480 과 같은 명령의 960 버전을 실행한다. scene480.rgb와 scene960.rgb를 PC의 DIR로 복사한다.
3. PC에서 python tools/upscale/aa_quality.py DIR match 를 실행한다. in.rgb를 기기에 복사해 ./aa aa.bin in.rgb out.rgb 를 실행한다. out.rgb를 DIR로 가져와 python tools/upscale/aa_quality.py DIR score 와 python tools/upscale/aa_verify.py DIR 을 실행한다.
4. 기기에서 배율을 수동으로 맞추고 sh sample.sh b1 형식으로 실행한다. b는 2배, c는 4배, e와 f는 2배에서 각각 AA 60과 AA 120이다. 태그별 txt와 e/f의 csv를 DIR로 복사한 뒤 python tools/upscale/scene_report.py DIR c1 b1 e2 e3 f1 f2 b2 c2 로 집계한다.
5. 공개된 결과만 다시 집계하려면 python tools/upscale/aa_quality.py tools/upscale report 를 실행한다. 게임 화면과 원본 캡처는 포함하지 않는다.
