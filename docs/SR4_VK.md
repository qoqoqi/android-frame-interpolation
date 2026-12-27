# 4배 복원 · Vulkan과 QNN HTP 사이의 AHB 공유

[기존 4배 복원](SR4.md)의 426×240 입력과 학습 가중치를 그대로 사용했다. Duo API 36, SKULL 3DS 1.0.170, QNN HTP 2.53.0에서 **같은 입력 600장의 계산 중앙값이 9.476ms에서 4.689ms로 50.5% 감소**했다. 최대 RGB 차이는 채널당 1/255였다. 이 실험은 adb용 실행기만 바꾼다.

## 무엇을 공유하나

~~~text
Live.mirror → Java ImageReader → RGB 파이프 → Vulkan 입력 저장 버퍼
  → prepare.comp 경로 → AHB 밝기 102,240 B → QNN HTP
  → AHB 잔차 1,635,840 B → restore.comp 경로 → 1704×960 RGB 저장 버퍼
~~~

- [Vulkan 호스트](../tools/upscale/sr4_vk.h)가 두 BLOB을 할당하고 각 버퍼를 Vulkan 외부 메모리와 QNN DMA-BUF 핸들에 한 번씩 등록한다. 등록용 mmap 주소를 CPU에서 읽거나 쓰지 않는다. 두 장치 사이에 앱이 텐서를 복사하지 않는다. 드라이버 내부 복사는 확인하지 않았다. Duo의 첫 번째 DMA-BUF fd와 [지정한 HTP ABI](../tools/upscale/htp253.h)에 의존한다.
- [같은 셰이더](../tools/upscale/sr4.comp)를 두 번 컴파일한다. 전처리는 4픽셀을 32비트 밝기 한 단어로 묶는다. 후처리는 입력 한 점당 5×5 이웃으로 4×4 바이큐빅을 계산하고 잔차 16개를 더해 포화 처리한다.
- 각 텐서는 Vulkan 사용 전후로 VK_QUEUE_FAMILY_FOREIGN_EXT와 소유권을 교환한다. 전처리 제출 후 펜스 완료 → 동기 graphExecute 반환 → 후처리 제출 후 펜스 완료 순이다. 동시에 처리하는 프레임은 한 장이다. 표의 전후처리 시간에는 큐 대기와 펜스 대기가 포함된다.
- 미러 획득, Java 픽셀 복사와 파이프 전송은 유지했다. 파이프에서 RGB를 호스트 일관성 메모리로 읽는다. 검증에는 출력 버퍼를 CPU에서 읽는다. 양쪽 시간에서 캡처·전송, 출력 비교, 파일 입출력, 계측용 축소와 최종 표시를 제외했다. 스왑체인, 게임 입력 지연과 실제 표시 FPS는 측정하지 않았다.

## 게임 미러 실측

실제 게임의 활성 레이어 sourceCrop은 각 실행 전과 마지막에 960×1706이었다. 이전에 관찰한 240p 제출과 다르다. 이번 입력은 이를 426×240으로 미러링한 결과다. **이미 높은 해상도로 제출하는 게임에서 일단 축소할 이유는 없다.** 저해상도로 입력이 주어진 경우의 처리 비용을 비교하기 위한 조건이다.

5회 반복마다 같은 프레임 비교 120장, Vulkan 단독 120장, 고해상도 기준 화질 비교 24장 순으로 실행했다. 각 프로세스 첫 입력을 경로마다 10회 예열했다. 비교 모드는 매 프레임 선후 순서를 바꿨다. CPU 열은 기존 NEON 전후처리와 일반 QNN 포인터, Vulkan 열은 AHB 공유와 셰이더를 썼다. P95는 정렬 후 올림 순위다.

| 구간 ms | CPU 중앙값 | CPU P95 | Vulkan 중앙값 | Vulkan P95 |
|---|---:|---:|---:|---:|
| 밝기 준비 | 0.043 | 0.096 | 0.718 | 4.359 |
| HTP 호출 | 2.281 | 2.902 | 1.914 | 2.343 |
| 색상 확대와 보정 | 7.099 | 8.049 | 1.436 | 4.995 |
| 전체 계산 | 9.476 | 10.525 | 4.689 | 8.387 |

같은 입력 비교에서 계산이 8.33ms를 넘은 횟수는 597/600 → 31/600이었다. Vulkan만 실행한 별도 600장에서는 중앙값 4.959ms, P95 8.220ms, 최대 15.574ms였다. 8.33ms 초과 25장, 16.67ms 초과 0장이다. 이 수치로 120Hz 표시 안정성을 판단할 수 없다. GPU 밝기 준비가 CPU보다 느려 다음에는 별도 제출을 기존 GPU 작업과 합치는 방식을 비교할 가치가 있다.

## 화질

- 동일 입력 600장 전체 RGB 절대차 합은 3,136이었다. 최대 차이가 1이므로 총 2,944,512,000개 채널 중 3,136개에서 1단계 차이가 발생했다.
- 고해상도 수신 120장은 양끝 한 열씩을 잘라 1704×960을 기준으로 사용했다. 프레임마다 4×4 면적 평균 후 4배 복원한 RGB MAE는 바이큐빅 3.6459, Vulkan + HTP 3.3367로 8.48% 감소했다. CPU + HTP와 Vulkan + HTP의 최대 채널 차이는 1이었다. 이 조건에서 전체 계산 P95는 CPU 11.480ms, Vulkan 11.483ms로 거의 같았다.
- 별도 게임 영상 24장의 960p MAE는 두 경로 모두 3.09745, 윤곽 MAE는 16.14635, PSNR은 31.538dB였다. RGB 채널 117,780,480개 중 245개가 1단계 달랐다. 기존 CPU 빌드의 출력은 이전 실험과 SHA-256이 일치했다.

[프레임별 시간과 오차](../tools/upscale/sr4_vk.csv)에서 both는 동일 입력, only는 Vulkan 단독, pair는 고해상도 기준, clip은 별도 영상이다. sum_abs와 max_abs는 두 경로의 채널 절대차 합과 최댓값이다. [별도 영상 점수](../tools/upscale/sr4_vk_scores.csv)의 htp는 Vulkan + HTP다.

## 재현

[기존 준비 절차](SR4.md)의 SDK, 모델, DEX, 임시 폴더 D와 RUN 환경을 사용한다. 다음은 저장소 루트에서 기존 실행기를 Vulkan 빌드로 교체하는 명령이다. 게임을 연 뒤에만 미러 명령을 실행한다. 로컬 측정 폴더는 실험마다 새로 만든다.

~~~sh
"$CLANG" --target=aarch64-linux-android31 -O3 -Wall -Wextra -Werror -DSR_VK tools/upscale/sr4.c -landroid -lvulkan -ldl -lm -o "$OUT/sr4"
for mode in prepare restore; do
  glslangValidator -V --target-env vulkan1.1 -Os "-D$mode" tools/upscale/sr4.comp -o "$OUT/$mode.spv"
  spirv-val --target-env vulkan1.1 "$OUT/$mode.spv"
done
adb -s "$SERIAL" push "$OUT/sr4" "$OUT/prepare.spv" "$OUT/restore.spv" "$D/"
adb -s "$SERIAL" shell "chmod 700 $D/sr4"
for i in 1 2 3 4 5; do
  adb -s "$SERIAL" shell "$RUN SR_COMPARE=1 app_process / GameMirror 240 sr4" > "$OUT/both$i.log"
  adb -s "$SERIAL" shell "$RUN app_process / GameMirror 240 sr4" > "$OUT/only$i.log"
  adb -s "$SERIAL" shell "$RUN SR_COMPARE=1 app_process / GameMirror 960 paired" > "$OUT/pair$i.log"
done
python tools/upscale/vk_report.py "$OUT"
~~~

별도 영상은 기존 절차의 test.rgb를 전송한 뒤 SR_COMPARE=1을 붙여 실행하고 표준 출력을 OUT/clip.log에 저장한다. test.out을 가져와 score4.py를 실행한다. Vulkan 빌드는 240p 모드의 추가 proxy 실험을 생략한다. 종료 후 두 SPIR-V 파일을 먼저 지우고 기존 정리 절차를 따른다.

~~~sh
adb -s "$SERIAL" shell "cd $D && rm -f prepare.spv restore.spv"
python tools/upscale/vk_report.py
python tools/upscale/vk_test.py
~~~
