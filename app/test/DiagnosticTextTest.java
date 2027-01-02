package local.fg.control;

import java.util.Locale;
import java.util.TimeZone;

/** The report is consumed by the feedback form and local diagnostics; its markers and event wording must not drift. */
public class DiagnosticTextTest {
    public static void main(String[] args) {
        final Locale language = Locale.getDefault();
        final TimeZone zone = TimeZone.getDefault();
        try {
            TimeZone.setDefault(TimeZone.getTimeZone("UTC"));
            Locale.setDefault(Locale.KOREAN);
            final long at = 1704067200000L; // 01-01 00:00:00 UTC
            check(DiagnosticText.dropped(0, 0, ""), "없음");
            check(DiagnosticText.dropped(at, -1, "연결 프로그램 응답 없음"), "01-01 00:00:00 연결 프로그램 응답 없음");
            check(DiagnosticText.dropped(at, 7000, ""), "01-01 00:00:00 (7초 만에)");
            check(DiagnosticText.dropped(at, 61000, "연결 프로그램 종료"), "01-01 00:00:00 연결 프로그램 종료 (1분 만에)");
            check(DiagnosticText.dropped(at, 3660000, ""), "01-01 00:00:00 (1시간 1분 만에)");
            check(DiagnosticText.recoveryFailure(0, ""), "없음");
            check(DiagnosticText.recoveryFailure(at, "ADB 등록 거부"), "01-01 00:00:00 ADB 등록 거부");
            check(DiagnosticText.eventTransport(""), "");
            check(DiagnosticText.eventTransport("와이파이: 없음"), " [와이파이: 없음]");

            Locale.setDefault(Locale.ENGLISH);
            check(DiagnosticText.dropped(at, 7000, ""), "01-01 00:00:00 (7 s after connecting)");
            check(DiagnosticText.dropped(at, 3660000, ""), "01-01 00:00:00 (1 h 1 min after connecting)");
            check(DiagnosticText.LAST, "\n기록(오래된 것부터):\n");
            final String head = "프레임 보간 0.25" + DiagnosticText.LAST;
            final String report = head + "[연결 시도]\n";
            if (DiagnosticText.logStart(report) != head.length()) throw new AssertionError("feedback log boundary");
            check(report.substring(DiagnosticText.logStart(report)), "[연결 시도]\n");
        } finally {
            Locale.setDefault(language);
            TimeZone.setDefault(zone);
        }
        System.out.println("diagnostic text ok");
    }

    private static void check(String actual, String expected) {
        if (!actual.equals(expected)) throw new AssertionError("Expected: " + expected + ", actual: " + actual);
    }
}
