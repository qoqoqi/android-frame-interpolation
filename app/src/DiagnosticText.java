package local.fg.control;

import static local.fg.control.Lang.t;

import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/** Stable diagnostics formatting shared by the report and both feedback destinations. No Android dependency. */
final class DiagnosticText {
    static final String LAST = "\n기록(오래된 것부터):\n";

    static int logStart(String report) {
        return report.indexOf(LAST) + LAST.length();
    }

    static String dropped(long at, long lived, String why) {
        if (at == 0) return "없음";
        final long after = lived / 60000;
        return eventTime(at) + (why.isEmpty() ? "" : " " + why) + (lived < 0 ? "" :
                " (" + (after >= 60 ? after / 60 + t("시간 ", " h ") : "") + (after == 0 ? lived / 1000 + t("초", " s") : after % 60 + t("분", " min")) + t(" 만에)", " after connecting)"));
    }

    static String recoveryFailure(long at, String phase) {
        return at == 0 ? "없음" : eventTime(at) + " " + phase;
    }

    private static String eventTime(long at) {
        return new SimpleDateFormat("MM-dd HH:mm:ss", Locale.ROOT).format(new Date(at));
    }

    static String eventTransport(String state) {
        return state.isEmpty() ? "" : " [" + state + "]";
    }

    private DiagnosticText() {}
}
