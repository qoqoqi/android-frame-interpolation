# Duo · SKULL 3DS에서 426×240 → 1704×960 NPU 복원

[후속 Vulkan 실험](SR4_VK.md)에서 AHB 공유와 GPU 전후처리를 적용해 같은 입력으로 비교했다.

**저해상도 제출이 확인되는 구간에만 적용할 후보**다. SKULL 3DS 1.0.170에서 같은 타이틀의 초기 Surface 버퍼는 240×426이었지만 이후 주행과 메뉴에서는 같은 레이어의 할당 크기와 sourceCrop이 960×1706으로 바뀌었다. 가로 화면 기준 426×240과 1706×960이다. 게임 실행 내내 240p라고 가정하면 오히려 정보를 잃는다. 크기 전환의 원인은 확인하지 않았다.

이 코드는 adb로 실행하는 독립 실험이다. 화면 표시, 앱 설정, 배포 엔진에는 연결하지 않았다. 기기에서 4배 RGB 결과까지 만들고 게임 이미지는 버린다. 1920×1080 추가 확대는 PC 평가에서만 수행했다.

## 실행 시간

Retroid Pocket Duo API 36, QNN HTP_QTI_AISW 2.53.0. [GameMirror](../tools/upscale/GameMirror.java)가 Live.findApps와 Live.mirror를 호출해 RGB를 파이프로 보낸다. [sr4.c](../tools/upscale/sr4.c)가 입력 밝기를 만들어 HTP에서 3×3 합성곱 세 층(1→32→32→16)을 실행한다. 입력과 활성값은 8비트다. 마지막 16개의 밝기 보정값을 CPU에서 4×4로 재배열해 NEON 바이큐빅 RGB에 더한다. HTP 실패 시 CPU 추론으로 대체하지 않는다.

| 426×240 미러 13회 × 120장 | 중앙값 ms | P95 ms | 최대 ms |
|---|---:|---:|---:|
| RGB → 밝기 | 0.040 | 0.086 | 1.333 |
| 동기 graphExecute | 2.261 | 2.881 | 3.601 |
| CPU 확대·보정 | 6.561 | 7.788 | 9.968 |
| 위 세 단계 합계 | **8.971** | **10.322** | 12.254 |

- [기기 기록](../tools/upscale/sr4_live.csv) 중 live1~10 및 live18~20이다. 각 프로세스마다 첫 입력으로 10번 예열했다. 보고한 시간은 단조 시계 기준이다. 모델 준비, 미러 획득, Java 픽셀 복사와 파이프 전송, 보조 평가, 화면 제출은 제외했다. 게임 화면에는 기존 FG 표시가 있었다. 이 프로토타입은 보간 엔진과 버퍼를 공유하지 않는다.
- 1,560건은 서로 다른 타임스탬프의 처리 횟수다. 정적인 구간과 중복 콘텐츠가 있다. 1706×960 제출이 측정 전후 확인된 마지막 360건의 HTP 중앙값/P95는 2.303/3.059ms, 합계는 9.472/10.993ms였다. 426×240은 모형 입력 크기를 가리킨다. 모든 표본이 원래 240p였다는 뜻은 아니다.
- 중앙값도 120Hz 한 주기(8.33ms)를 넘는다. 60Hz 원본마다 한 번 처리하는 경우를 별도로 검증해야 한다. 다음 최적화 후보는 Vulkan 합성 단계에서 색상 확대와 잔차 재배열을 함께 수행하는 것이다. 전력·입력 지연·실시간 표시 FPS는 측정하지 않았다.

## 실제 게임 화질

동일 프레임에서 짝을 만들어 기기 안에서 비교했다. SKULL 3DS의 마리오 카트 7에서 1706×960 미러의 좌우 한 열씩을 제외한 1704×960을 기준으로 사용했다. 4×4 평균으로 426×240을 만들고 바이큐빅과 HTP 보정 결과의 8비트 RGB 평균 절대 오차를 비교했다.

| 구간 | 프레임 | 바이큐빅 | HTP 보정 | 감소율 |
|---|---:|---:|---:|---:|
| 움직이는 코스 미리보기 live14~17 | 96 | 3.6655 | 3.3577 | **8.40%** |
| 정적 메뉴 포함 live12~17 | 144 | 2.9794 | 2.7148 | **8.88%** |

144장 중 2장에서 악화됐다. 첫 고해상도 시도 live11은 자식 프로세스 실패로 완료되지 않아 제외했다. 실패 원인은 확정하지 못했다. 위 평가는 고해상도 화면을 인위적으로 낮춘 실험이다. 실제 240p 렌더링과 고해상도 렌더링은 안티앨리어싱과 HUD가 다를 수 있다.

저해상도 직접 수신 시에는 같은 장면의 고해상도 정답이 없다. 보조 지표로 네 장마다 한 번씩 입력 왼쪽 424×240을 106×60으로 줄이고 가장자리 복제로 고정 입력을 채웠다. 4배 복원 후 경계 16픽셀을 뺀 밝기 오차는 390장에서 10.3224 → 9.7960이었다. 이 proxy 열은 1704×960 화질 지표와 합치지 않는다.

## 별도 평가 영상

[기존 학습용 4개 영상](../tools/upscale/sources.csv)의 96장으로 4,000회 학습했다. 후반부에는 가중치 양자화를 모사했다. 평가 영상 4개에서 6장씩 1080p → 1704×960 → 426×240으로 축소했다. [기기 출력 평가](../tools/upscale/sr4_scores.csv)에서 960p는 중간 기준 영상과, 1080p는 최초 기준 영상과 비교한다. 1080p 열에서는 일반 확대는 입력을 직접 확대하고 HTP는 4배 출력에 바이큐빅을 한 번 더 적용했다.

| 방식 | 960p MAE ↓ | 960p 윤곽 MAE ↓ | 1080p MAE ↓ | 1080p PSNR ↑ |
|---|---:|---:|---:|---:|
| 바이큐빅 | 3.2158 | 17.3605 | 3.6790 | 29.925 |
| 바이큐빅 + 선명화 | 3.1788 | 16.9243 | 3.6453 | 30.028 |
| HTP + CPU | **3.0974** | **16.1464** | **3.5572** | **30.268** |

24장 전체에서 NEON과 초기 스칼라 버전의 차이는 117,780,480개 채널 중 126개에서 1단계였다. 최종 실행 파일로 같은 24장을 다시 처리한 출력은 NEON 평가본과 바이트 단위로 일치했다.

## 재현

[기본 실험 환경](UPSCALE.md)에 Android NDK r27c와 사용자가 준비한 arm64 QNN 런타임이 필요하다. [최소 ABI 선언](../tools/upscale/htp253.h)은 이 기기에서 확인한 HTP 빌드 v2.53.0.261127142438 (core 2.42.0, backend 5.53.0)에만 사용한다. 다른 버전은 지원하지 않는다. SDK와 런타임은 포함하지 않는다. 모델 파일은 이 실험에서 학습한 HWIO 가중치다.

저장소 루트에서 빈 작업 디렉터리 OUT을 사용한다. 아래는 POSIX 셸 예시다. CLANG은 NDK의 clang, SDK는 Android SDK 경로다. SERIAL은 Duo의 adb 일련번호다. QNN은 기기에서 HTP, Prepare, Stub, Skel과 System 라이브러리를 준비한 디렉터리다.

~~~sh
mkdir -p "$OUT/classes"
"$CLANG" --target=aarch64-linux-android31 -O3 -Wall -Wextra -Werror tools/upscale/sr4.c -ldl -lm -o "$OUT/sr4"
javac -source 17 -target 17 -cp "$SDK/platforms/android-35/android.jar" -d "$OUT/classes" live/Live.java live/java/ServerJars.java tools/upscale/GameMirror.java
"$SDK/build-tools/35.0.0/d8" --min-api 31 --lib "$SDK/platforms/android-35/android.jar" --output "$OUT" $(find "$OUT/classes" -name '*.class')
D=$(adb -s "$SERIAL" shell mktemp -d /data/local/tmp/sr4.XXXXXX | tr -d '\r')
test -n "$D" || exit 1
adb -s "$SERIAL" push "$OUT/sr4" "$OUT/classes.dex" tools/upscale/sr4.bin "$D/"
adb -s "$SERIAL" shell "chmod 700 $D/sr4"
RUN="cd $D && export LD_LIBRARY_PATH=$QNN ADSP_LIBRARY_PATH=$QNN CLASSPATH=$D/classes.dex &&"
~~~

게임이 표시되는 동안만 실행한다. SurfaceFlinger에서 활성 SurfaceView와 해당 BLAST 버퍼 크기를 전후로 확인한다. paired는 가로 기준 1706×960 제출이 확인된 경우에만 해석한다. 게임 화면은 파일에 기록하지 않는다.

~~~sh
adb -s "$SERIAL" shell "$RUN app_process / GameMirror 240 sr4" > "$OUT/direct.txt"
adb -s "$SERIAL" shell "$RUN app_process / GameMirror 960 paired" > "$OUT/pair.txt"
python tools/upscale/report4.py "$OUT/results.csv" "$OUT/direct.txt" "$OUT/pair.txt"
python tools/upscale/report4.py
python tools/upscale/sr4_test.py
~~~

별도 영상 실험에서만 아래 절차로 로컬 평가 입력과 출력을 전송한다. CLIPS에는 기존 평가의 ID.mp4 파일이 필요하다. train4.py는 평가 입력과 재학습 모델을 생성한다. 위 명령으로 기기에 올린 저장소 모델이 측정 기준이다.

~~~sh
python tools/upscale/train4.py "$CLIPS" "$OUT"
adb -s "$SERIAL" push "$OUT/test.rgb" "$D/"
adb -s "$SERIAL" shell "$RUN ./sr4 sr4.bin test.rgb test.out"
adb -s "$SERIAL" pull "$D/test.out" "$OUT/test.out"
python tools/upscale/score4.py "$CLIPS" "$OUT"
~~~

작업 후에는 이번에 만든 기기 임시 파일만 정리한다.

~~~sh
adb -s "$SERIAL" shell "cd $D && rm -f classes.dex sr4 sr4.bin test.rgb test.out && rmdir $D"
~~~
