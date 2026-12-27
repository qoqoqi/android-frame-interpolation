package local.fg.control;

import java.io.ByteArrayInputStream;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.Random;
import java.util.zip.GZIPInputStream;

/** The address of the feedback form: short enough for Google, and the diagnostics come out of it as they went in. */
public class FeedbackTest {
    static final String FORM = "https://docs.google.com/forms/d/e/1FAIpQLSc0000000000000000000000000000000000000000000000000/viewform";

    public static void main(String[] args) throws Exception {
        final String head = "프레임 보간 0.21\n기기: AYN Odin3 (QTI SM8750)\nAndroid 15, build\n연결: 됨, 등록: 함\n기록(오래된 것부터):\n";
        final String small = head + "  1.0초 연결됨\n";
        final String a = Feedback.address(FORM, "entry.12", "entry.34", "AYN Odin3 & 앱 0.21", small, head.length());
        check(a.startsWith(FORM + "?usp=pp_url&entry.12=") && URLDecoder.decode(field(a, "entry.12"), "UTF-8").equals("AYN Odin3 & 앱 0.21"), "device");
        check(unpack(field(a, "entry.34")).equals(small), "a short report comes out whole");

        // Starter keeps 5,000 letters and Broker sends 1,500 bytes: that much goes in whole, even when it is hard to pack
        check(unpack(field(Feedback.address(FORM, "entry.12", "entry.34", "x", head + log(6500), head.length()), "entry.34")).equals(head + log(6500)), "the longest report comes out whole");

        final String log = log(20000), newest = log.substring(log.lastIndexOf("\n", log.length() - 2) + 1);
        final String b = Feedback.address(FORM, "entry.12", "entry.34", "x", head + log, head.length());
        final String out = unpack(field(b, "entry.34"));
        check(b.length() <= Feedback.LONGEST, "length " + b.length());
        check(out.startsWith(head + "(앞부분 생략)\n") && out.endsWith(newest), "the oldest lines go first");
        check(b.matches("[A-Za-z0-9:/?&=._%+*-]+"), "nothing left to escape");
        check(Feedback.engine(2, "0.24-e2", false, false).equals("엔진 2") && Feedback.engine(3, "x", false, true).equals("엔진 3 (시험판 x)")
                && Feedback.engine(3, "x", true, true).equals("엔진 3 (직접 만든 것 x)"), "engine");
        System.out.println("feedback address ok");
    }

    static String log(int letters) {
        final Random r = new Random(1);
        final StringBuilder b = new StringBuilder();
        for (int i = 0; b.length() < letters; ++i) b.append(String.format("%6d초 끊긴 뒤 다시 연결 %016x\n", i, r.nextLong()));
        return b.toString();
    }

    static String field(String url, String name) {
        final int i = url.indexOf("&" + name + "=") + name.length() + 2, end = url.indexOf('&', i);
        return end < 0 ? url.substring(i) : url.substring(i, end);
    }

    static String unpack(String s) throws Exception {
        check(s.startsWith("FG1."), "mark");
        return new String(new GZIPInputStream(new ByteArrayInputStream(Base64.getUrlDecoder().decode(s.substring(4)))).readAllBytes(), StandardCharsets.UTF_8);
    }

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }
}
