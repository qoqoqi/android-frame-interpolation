package local.fg.control;

public class SessionTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        check(Session.screen(2880, 1800, 1800, 2880, 1, 0, 144).equals("2880x1800, 패널 1800x2880 (눕혀 씀), 회전 90°, 144Hz"));
        check(Session.screen(1280, 960, 960, 1280, 1, 3, 119.9f).equals("1280x960, 패널 960x1280 (눕혀 씀), 회전 90° 장착 270°, 120Hz"));
        check(Session.screen(1920, 1080, 1920, 1080, 0, 0, 60).contains("(그대로)"));

        // the table as a Retroid Pocket Nova prints it, a screen that is off, and a layer that went to the GPU
        final String row = "  rel      0 |            0 |            0 |     %s |          0 |    0    0 1280  960 |\n";
        final String table = "Display 1 (inactive) HWC layers:\n" + String.format(row, "CLIENT") + "\nDisplay 463 (active) HWC layers:\n-----\n Layer name\n Z |  Window Type |  Layer Class |  Comp Type |\n bbq-wrapper#1\n"
                + String.format(row, "DEVICE") + " bbq-wrapper#2\n" + String.format(row, "CLIENT") + "\n | CLIENT |\n";
        check(Session.layers(table).equals("층 2개 중 GPU 합성 1개"));
        check(Session.layers("").isEmpty() && Session.layers("Permission Denial").isEmpty());

        check(Session.counts("statsEnd = 5\ntotalFrames = 451\nmissedFrames = 3\nclientCompositionFrames = 451\nrefreshRateSwitches = 14\ncompositionStrategyChanges = 2\n", "").equals("화면 451장, 놓침 3, 주사율 바뀜 14번, 합성 방식 바뀜 2번"));
        check(Session.counts("", "").isEmpty() && Session.counts("", "totalFrames = 4\n").isEmpty() && Session.counts("totalFrames = 4\nmissedFrames = 3\n", "totalFrames = 4\nmissedFrames = 3\n").isEmpty());
        check(Session.counts("totalFrames = 451\nmissedFrames = 3\nrefreshRateSwitches = 14\n", "totalFrames = 400\nmissedFrames = 3\nrefreshRateSwitches = 20\n").equals("화면 51장, 놓침 0, 주사율 바뀜 14번"));

        final Session s = new Session(1000);
        s.rate("FPS 60 80");
        s.rate("FPS 50 60");
        s.rate("FPS 1 1");
        s.rate("FPS 120 120 rest");
        s.rate("FPS 0 0 rest");
        s.rate("FPS x");
        s.stat("STAT rest=0 light=1 gpu_ms=9");
        s.stat("STAT rest=1 light=0 gpu_ms=1");
        final Session b = new Session(0);
        b.black("BLACK 3");
        check(b.text(1000).endsWith("검은 복사본: 3번"));
        s.window("window: x");
        check(s.window.isEmpty());
        s.window("window: 1920x1080, turned 0 of 1");
        check(s.window.equals("보간 그림: 1920x1080, 돌릴 필요 없음"));
        s.window("window: 1920x1080, turned 0 of 2");
        check(s.window.equals("보간 그림: 1920x1080, 돌리지 않음(2)"));
        s.window("window: 1800x2880, turned 90 of 2");
        check(s.text(62000).equals("지금 보간: 1분 1초, 평균 55 → 70fps (가장 낮을 때 60), 쉰 시간 2초\n보간 그림: 1800x2880, 미리 90° 돌림\nSTAT rest=0 light=1 gpu_ms=9"));
        s.end = 62000;
        s.why = "acquire timeout";
        s.layers = "층 2개 중 GPU 합성 1개";
        check(s.text(182000).equals("지난 보간: 1분 1초, 2분 전에 끝남, 평균 55 → 70fps (가장 낮을 때 60), 쉰 시간 2초\n멈춘 까닭: acquire timeout\n보간 그림: 1800x2880, 미리 90° 돌림\n층 2개 중 GPU 합성 1개\nSTAT rest=0 light=1 gpu_ms=9"));
        System.out.println("diagnostics of the last session ok");
    }
}
