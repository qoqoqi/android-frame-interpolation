# SuperScale 1x 두 모델의 SKULL 화질과 Duo HTP 실행 비용

**두 모델 모두 현재 실시간 경로에 넣기에는 느리다.** PC에서 4배 기준 윤곽 오차가 1% 미만으로 줄었고 평균 RGB 오차는 늘었다. Duo에서 SPAN 한 장의 HTP 실행만 498.5 ms였다. 앱의 동작은 변경하지 않았다.

## PC 화질

[Kim2091의 SuperScale 릴리스](https://github.com/Kim2091/Kim2091-Models/releases/tag/1x-SuperScale)에서 기본 SPAN과 RealPLKSR Small을 사용했다. Alt 버전은 제외했다. 저자가 표시한 모델 라이선스는 CC BY-NC-SA 4.0이다. 가중치와 변환된 모델, 게임 영상은 PR에 포함하지 않는다. [공식 파일 목록](https://github.com/Kim2091/Kim2091-Models/releases/expanded_assets/1x-SuperScale)과 [체크섬 검증 코드](../tools/upscale/super_pc.py)를 참조한다.

Duo의 SKULL 3DS 마리오 카트 7 요시 선택 화면을 다시 캡처했다. 4배 41장에 대해 2배 251장에서 [기존 방식](SKULL_SCENE.md)으로 가까운 자세를 찾았다. 동일한 852×480 RGB를 두 모델에 입력해 CUDA PyTorch FP32로 처리했다. 모델 출력도 852×480이다. 2배 및 두 출력 모두 bicubic으로 1704×960에 맞추고, 1706×960의 4배 기준은 면적 보간으로 맞췄다. 중앙 [512,1192) × [480,900)에서 밝기 3×3 최대·최소 차이 24 이상을 윤곽으로 정의했다.

| 거리 2 이하 34쌍 | RGB MAE ↓ | 윤곽 MAE ↓ | PSNR dB ↑ | 윤곽 오차 개선 장수 |
|---|---:|---:|---:|---:|
| 네이티브 2배 | 3.6672 | 15.8251 | 28.2255 | 기준 입력 |
| 2배 + SPAN | 3.9503 | 15.7044 | 28.5852 | 24/34 |
| 2배 + RealPLKSR Small | 4.0525 | 15.7106 | 28.5818 | 23/34 |
| 네이티브 4배 | 0 | 0 | — | 참조 영상 |

SPAN과 RealPLKSR의 윤곽 오차는 2배 대비 각각 0.76%, 0.72% 감소했다. 두 모델 모두 34장 전체에서 PSNR과 RGB MAE가 동시에 올랐다. 큰 오차에 민감한 PSNR이 좋아져도 평균 절대 오차는 늘 수 있다. 전체 41장의 윤곽 MAE는 순서대로 22.0974, 21.9416, 21.9704였다. 독립적으로 녹화해 게임 틱 차이가 있고 시간축 깜빡임이나 레이스 장면은 측정하지 않았다. [자세별 결과](../tools/upscale/super_quality.csv)

## QNN 변환과 실기 검증

[변환기](../tools/upscale/super_export.py)가 Spandrel 평가 모드의 합성곱 가중치를 HWIO로 저장하고 NHWC 연산 목록을 만든다. SPAN의 Conv3XC는 평가용 커널로 합쳤다. RealPLKSR의 Mish는 s = sigmoid(−x)일 때 x × (1−s²)/(1+s²)로 계산한다. 모델별로 71개와 183개 연산을 [실기 실행기](../tools/upscale/super_htp.c)가 QNN 2.53.0 HTP 그래프로 구성한다. 독립 배포용 DLC나 직렬화된 context binary를 생성하지 않는다.

- 초기에 직접 FP16 합성곱을 시험했을 때 API가 성공을 반환해도 SPAN은 전부 검은색, RealPLKSR은 입력 그대로였다. 이 실행 기록은 제외했다. 실제 사용 경로는 저장용 FP16 가중치를 읽어 합성곱 가중치 8비트, 활성값 16비트, 합성곱 편향 32비트로 양자화한다. QNN CPU 백엔드 대체는 없다.
- [보정](../tools/upscale/super_calibrate.py)은 같은 장면 2배 영상에서 40장 간격으로 뽑은 7개 영역에 의존한다. 보정 영역에서 양자화 전 연산 목록을 PC로 다시 계산한 원본 모델 대비 RGB MAE는 SPAN 0.0060, RealPLKSR 0.0025였다. PC 34쌍 결과는 양자화하기 전 모델로 측정했다. 실기 수치는 다른 게임에 대한 일반화 검증이 아니다.
- 듀오에서 SKULL을 홈으로 내리고 두 화면을 끈 상태로 같은 입력 3장을 재생했다. 예열 2회를 뺀 3회의 중앙값이다. HTP 열은 동기 graphExecute 호출 시간의 프레임별 합이다. 루프는 입력 변환과 결과 조립을 포함한다. 그래프 준비, 파일 읽기·쓰기, 실시간 캡처, 화면 표시 시간은 제외했다. 전력 모드는 별도로 고정하지 않았다.

| 852×480 한 장 | HTP 실행 ms | 루프 ms | PC 동일 모델 대비 RGB MAE ↓ | 입력 대비 RGB 변화량 |
|---|---:|---:|---:|---:|
| SPAN 전체 한 번 | 498.49 | 499.11 | 1.332 | 1.757 |
| SPAN 40타일 | 1056.41 | 1062.68 | 1.332 | 1.757 |
| RealPLKSR Small 40타일 | 9536.34 | 9542.58 | 0.068 | 1.138 |

160×144 타일에서 경계 여유를 24픽셀로 두고 최대 112×96을 취해 8×5개로 조립했다. 양 끝은 원래 화면 경계에 맞춘다. SPAN의 타일 처리와 단일 실행은 세 장의 16비트 RGB 결과가 바이트 단위로 같았다. 더 큰 RealPLKSR은 메모리 부담을 줄이기 위해 타일 방식만 시험했다. 이 경우 타일 경계의 영향까지 PC와의 차이에 포함된다. 9.54초를 단일 그래프 실행 시간으로 해석할 수 없다.

세 장에서 4배 기준 윤곽 MAE는 원본 2배 15.354, Duo SPAN 17.338, Duo RealPLKSR 15.431이었다. PC와 실기 출력 차이가 특히 큰 SPAN은 추가 양자화 검증이 필요하다. 이 측정은 특정 구현의 오프라인 비용이다. 실시간 FPS, GPU 부하, 소비전력이나 기기의 최적 성능을 뜻하지 않는다. [실기 프레임별 로그](../tools/upscale/super_htp.csv)

## 재현 순서

1. Android 35 SDK와 NDK, [Duo QNN 환경](SR4.md), Python CUDA PyTorch 2.11, torchvision 0.26, Spandrel 0.4.2, safetensors 0.8, OpenCV와 NumPy를 준비한다. 빈 DIR에 공식 파일 1x-SuperScale_SPAN.safetensors와 1x-SuperScale_RPLKSR_S.safetensors를 둔다.
2. [기존 캡처 도구](SKULL_AA.md)로 scene480.rgb와 scene960.rgb를 DIR에 둔다. 저장소 루트에서 아래를 실행한다. 마지막 명령은 arm64 HTP용이며 직접 생성한 신뢰할 수 있는 파일만 사용한다.

~~~sh
python tools/upscale/aa_quality.py "$DIR" match
python tools/upscale/super_pc.py "$DIR" run
python tools/upscale/super_export.py "$DIR"
python tools/upscale/super_calibrate.py "$DIR"
"$CLANG" --target=aarch64-linux-android33 -O3 -Wall -Wextra -Werror tools/upscale/super_htp.c -ldl -lm -o "$DIR/bench"
~~~

3. Duo 전용 작업 폴더에 bench, probe.rgb, 각 모델의 .ops, .fp16, .ranges를 복사한다. QNN 라이브러리 경로를 설정한 기기 셸에서 실행한다. CROP 환경 변수는 설정하지 않는다. 전체 SPAN 결과가 타일 출력을 덮어쓰지 않도록 두 실행을 분리한다.

~~~sh
chmod 755 bench
./bench SPAN 160 144 3 > SPAN.csv
./bench RPLKSR_S 160 144 3 > RPLKSR_S.csv
cp SPAN.out tiles.out
./bench SPAN 852 480 3 > whole.csv
cp SPAN.out whole.out
cp tiles.out SPAN.out
~~~

4. SPAN, RPLKSR_S, whole의 .csv 및 .out을 PC DIR로 복사하고 python tools/upscale/super_report.py DIR 로 집계한다. 공개된 PC 점수는 python tools/upscale/super_pc.py tools/upscale report 로 재집계할 수 있다. 회귀 검사는 python -m unittest discover -s tools/upscale -p '*_test.py' 로 실행한다.
