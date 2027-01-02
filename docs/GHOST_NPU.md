# 보간 중 가짜 윤곽과 윤곽 누락을 줄이는 NPU 실험

**기본 적용 보류.** 30→60에서 모델이 가짜 윤곽을 줄이는 대신 네 영상 모두에서 실제 윤곽을 더 많이 놓쳤다. 윤곽 보호를 추가하면 누락은 줄지만 가짜 윤곽 감소 효과가 사라진다. 앱 동작은 변경하지 않았다.

## 측정 범위

PC Vulkan에서 mplan.fine의 기존 보간 결과 E를 만들고, 같은 모션 벡터로 A와 B를 각각 중간 시점으로 이동한 WA, WB를 따로 추출했다. 장면 전환에서는 A를 유지한다. 후보는 E, A, B, 두 원본의 평균, WA, WB다.

1920×1080을 12×12 픽셀씩 묶은 160×90 격자에서 E/A/B/WA/WB의 평균 밝기와 3×3 윤곽 강도, 밝기 차이 6개를 입력한다. 3×3 합성곱 세 층(16→16→16→6, INT8, ghost.bin 5,636바이트)이 후보별 예상 이득 (E의 RGB MAE − 후보의 RGB MAE)/64를 추정한다. 가장 좋은 후보를 골라 이득에 따라 3~12 양자화 단계에서 점진적으로 섞는다. E=A 또는 A=B인 경우 건너뛴다. 보호형은 원본 및 이동 후의 밝기 차이로 보정 영역을 제한하고 E의 강한 윤곽이 약해지면 보정량을 줄인다.

실제 게임 영상에서 A와 B 사이의 원본 프레임을 학습 목표와 평가 기준으로만 사용했다. 영상마다 6구간에서 이력을 초기화하고 두 쌍을 예열한 뒤 네 쌍씩 평가했다. 학습 영상 5개(3vi6o5, 6a362u, c9yvn0, dtb7wc, dwc614)에서 양끝 중 하나와 중간 프레임의 RGB MAE가 0.5 미만인 쌍을 제외해 112쌍을 사용했다.

## 결과

각 행은 영상 4개, 96쌍 전체의 집계다. 60fps 원본으로 30→60을 모의했다. 보호 조건은 이 결과를 본 뒤 정했다. 추가 검증은 다른 720p 30fps 영상 4개를 1080p로 확대해 15→30을 모의했다. 두 집단은 영상과 해상도도 달라 차이를 FPS만으로 설명할 수 없다.

| 모의 입력→출력 | 방식 | 전체 MAE | 이동 윤곽 MAE | 충돌 영역 MAE | 가짜 윤곽 비율 | 누락 비율 |
|---|---|---:|---:|---:|---:|---:|
|30→60|기존|4.651|21.504|26.406|4.323%|14.673%|
|30→60|NPU|4.665|21.485|25.698|3.928%|14.903%|
|30→60|NPU + 보호|4.647|21.492|26.256|4.362%|14.615%|
|15→30|기존|3.302|21.764|24.605|3.166%|21.660%|
|15→30|NPU|3.264|21.301|23.525|2.641%|21.119%|
|15→30|NPU + 보호|3.297|21.729|24.341|3.184%|21.496%|

모든 지표는 낮을수록 좋다. 밝기 차이가 12 이상인 원본 픽셀 중 WA와 WB의 밝기 차이가 24 이상이면 충돌 영역으로 본다. 같은 원본 변화 조건에서 정답의 3×3 윤곽 강도가 24 이상이면 이동 윤곽이며 그중 출력 강도가 12 미만이면 누락이다. 정답 강도가 12 미만인 변화 픽셀 중 출력 강도가 24 이상인 비율을 가짜 윤곽으로 집계했다. 실제 가림이나 눈에 보이는 고스팅을 직접 분류한 값은 아니다.

30→60에서 거의 반복되는 프레임을 제외한 79쌍도 가짜 윤곽 −9.17%, 누락 +1.58%로 같은 경향이다. 50ouyb는 가짜 윤곽도 6.54% 늘었다. 15→30의 누락 개선은 주로 3dyafj에서 나왔다. 나머지 세 영상은 누락이 늘었고 특히 jjpv6s에서는 가짜 윤곽 −30.93%, 누락 +10.87%, 충돌 오차 +14.72%였다. 모두 보호 전 기존 대비 상대 변화다.

## Duo에서 측정한 범위

화면을 끈 상태에서 QNN HTP로 각 집단을 3회 반복했다. 회당 예열 10회 이후 96회씩 총 576회 측정했다. 세 번의 출력은 바이트 단위로 같았다. CPU와의 최대 점수 차이는 양자화 두 단계였다.

| 입력 집단 | 추론 p50 | p95 | p99 |
|---|---:|---:|---:|
|30→60|0.665 ms|0.747 ms|0.770 ms|
|15→30|0.681 ms|0.775 ms|0.863 ms|

Duo가 반환한 점수로 PC에서 합성하고 평가했다. 시간에는 특징 추출, 합성, 화면 표시가 빠져 있다. 실시간 AHB 연동이나 게임 중 페이싱은 검증하지 않았다.

## 재현

저장소 루트에서 아래 명령으로 [기본 결과](../tools/upscale/ghost_scores.csv)와 [추가 결과](../tools/upscale/extra_scores.csv)를 집계한다.

~~~sh
python tools/upscale/ghost_report.py tools/upscale report
python tools/upscale/ghost_report.py tools/upscale extra-report
~~~

원본 영상은 포함하지 않는다. 다시 측정하려면 Python 환경에 NumPy, OpenCV, PyTorch, vulkan, cffi를 설치하고 Vulkan GPU와 약 9GB의 캐시 공간을 준비한다. CLIPS는 영상 폴더, GLSLANG과 SPIRV_VAL은 실행 파일 경로다. 학습을 생략할 경우 저장된 ghost.bin을 OUT에 복사한다.

~~~sh
python tools/upscale/ghost_data.py CLIPS OUT GLSLANG SPIRV_VAL
python tools/upscale/ghost_train.py OUT train
python tools/upscale/ghost_train.py OUT reference
python tools/upscale/ghost_data.py CLIPS EXTRA GLSLANG SPIRV_VAL extra
cp OUT/ghost.bin EXTRA/
python tools/upscale/ghost_train.py EXTRA extra
"$CLANG" --target=aarch64-linux-android31 -O3 -Wall -Wextra -Werror tools/upscale/ghost_htp.c -ldl -lm -o ghost
~~~

NDK clang으로 만든 ghost와 각 폴더의 ghost.in, ghost.bin을 기기의 임시 폴더에 복사한다. [SR4 환경](SR4.md)에서 QNN 라이브러리 경로를 LD_LIBRARY_PATH와 ADSP_LIBRARY_PATH에 설정하고 해당 폴더에서 chmod 755 ghost 후 ./ghost > timing.csv 를 실행한다. 집단마다 ghost.out과 timing.csv를 해당 PC 폴더로 회수한다.

~~~sh
python tools/upscale/ghost_report.py OUT score
python tools/upscale/ghost_report.py EXTRA extra
~~~

추가 집단의 ghost_scores.csv와 ghost_timing.csv는 저장소에서 extra_scores.csv와 extra_timing.csv로 구분한다.
