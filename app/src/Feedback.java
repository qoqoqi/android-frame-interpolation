package local.fg.control;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.zip.GZIPOutputStream;

/**
 * The address of the feedback form with the diagnostics filled in, for those without a GitHub account. The form
 * takes about 8,000 characters in an address and a Korean letter costs nine of them, so the diagnostics go in
 * packed: tools/feedback/devices.py unpacks them. Nothing Android in here, so that tools/test.sh can run it.
 */
final class Feedback {
    /** What tools/feedback/form.gs printed. */
    static final String FORM = "https://docs.google.com/forms/d/e/1FAIpQLSfeIXsDC8ASa5yOdLksh405l2qR5708f8IS955q8WLQNR0YjQ/viewform", DEVICE = "entry.484374718", DIAG = "entry.1622681009";

    static final int LONGEST = 7500;
    private static final String CUT = "(앞부분 생략)\n";

    /** `log` is where the log starts in `report`; its oldest lines go first when all of it would be too long. */
    static String address(String form, String deviceEntry, String diagEntry, String device, String report, int log) throws IOException {
        final String start = form + "?usp=pp_url&" + deviceEntry + "=" + java.net.URLEncoder.encode(device, "UTF-8") + "&" + diagEntry + "=";
        final String head = report.substring(0, log);
        String tail = report.substring(log), cut = "";
        for (; ; ) {
            final String all = start + pack(head + cut + tail);
            final int line = tail.indexOf('\n');
            if (all.length() <= LONGEST || line < 0) return all;
            tail = tail.substring(line + 1);
            cut = CUT;
        }
    }

    /** The engine in the line about the device: its number, and its name if it is not one given out for everyone. */
    static String engine(int number, String name, boolean foreign, boolean trial) {
        return "엔진 " + number + (foreign ? " (직접 만든 것 " + name + ")" : trial ? " (시험판 " + name + ")" : "");
    }

    /** Letters that need no escaping in an address. */
    static String pack(String s) throws IOException {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (GZIPOutputStream z = new GZIPOutputStream(b)) {
            z.write(s.getBytes(StandardCharsets.UTF_8));
        }
        return "FG1." + Base64.getUrlEncoder().withoutPadding().encodeToString(b.toByteArray());
    }
}
