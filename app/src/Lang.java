package local.fg.control;

import java.util.Locale;

/** The words on the screen: Korean where the system is Korean, English everywhere else. The diagnostics stay Korean (tools/feedback reads them). */
final class Lang {
    static boolean korean() {
        return Locale.getDefault().getLanguage().equals("ko");
    }

    static String t(String korean, String english) {
        return korean() ? korean : english;
    }

    /** Korean sentences that were written down or came from the broker, which does not know the app's language. */
    private static final String[][] TOLD = {
            {"다른 프레임 보간 앱이 보간하고 있어 이 앱은 쉽니다. 이 앱을 쓰려면 그 앱을 끄세요.", "Another frame interpolation app is interpolating, so this one rests. Turn that one off to use this one."},
            {"시험 엔진이 계속 멈춰 앱에 든 엔진으로 돌아왔습니다: ", "The trial engine kept stopping, so the one in the app is back: "},
            {"화면 정보를 읽지 못했습니다: ", "Could not read the display information: "},
            {"시작하지 못했습니다: ", "Could not start: "},
            {"보간이 계속 멈춰 중단했습니다: ", "Interpolation kept stopping, so it was turned off: "},
            {"이 기기의 GPU에 보간에 필요한 기능이 없어 쓸 수 없습니다: ", "The GPU of this device lacks something interpolation needs, so it cannot be used: "},
            {"보간이 멈춰 다시 시작합니다: ", "Interpolation stopped and is starting again: "},
            {" (종료 코드 ", " (exit code "},
            {"연결 프로그램 종료 (무선 디버깅을 끈 직후)", "helper ended (right after wireless debugging was turned off)"},
            {"연결 프로그램 종료", "helper ended"},
            {"연결 프로그램 응답 없음", "helper did not answer"}};

    static String told(String s) {
        if (!korean()) for (String[] w : TOLD) s = s.replace(w[0], w[1]);
        return s;
    }

    private Lang() {
    }
}
