package local.fg.control;

import java.util.Arrays;

public class PolicyTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        // Live always wins (even with Wi-Fi and USB off); a second tap never starts another active attempt.
        for (int mask = 0; mask < 32; mask++) {
            boolean live = (mask & 1) != 0, busy = (mask & 2) != 0, registered = (mask & 4) != 0;
            boolean usb = (mask & 8) != 0, wifi = (mask & 16) != 0;
            RecoveryStep step = RecoveryStep.choose(live, busy, registered, usb, wifi);
            check((step == RecoveryStep.RETRY) == (!live && !busy && registered && usb && wifi));
            check((step == RecoveryStep.WIFI) == (!live && !busy && registered && usb && !wifi));
            check((step == RecoveryStep.USB) == (!live && !busy && registered && !usb));
            check((step == RecoveryStep.REGISTER) == (!live && !busy && !registered));
            check((step == RecoveryStep.BUSY) == (!live && busy));
            check((step == RecoveryStep.LIVE) == live);
        }
        final long minute = 60 * 1000L;
        check(Policy.retryDelay(0) == 0 && Policy.retryDelay(2) == 0);
        check(Policy.retryDelay(3) == 10 * minute && Policy.retryDelay(4) == 20 * minute);
        check(Policy.retryDelay(7) == 120 * minute && Policy.retryDelay(1000) == 120 * minute);  // never gives up, never hurries

        final long week = Policy.KEY_DAYS * Policy.DAY;
        check(Policy.expires(1000, week) == 1000 + week);
        check(Policy.expires(1000, 0) == 0 && Policy.expires(0, week) == 0);  // never, and not known
        check(Policy.daysLeft(week, 0) == 7 && Policy.daysLeft(week, 1) == 7 && Policy.daysLeft(week, week - 1) == 1);
        check(Policy.daysLeft(week, week) == 0 && Policy.daysLeft(week, 2 * week) == 0);

        // which of two brokers ends the other: the one that came later, and never both or none
        final String old = "27943 (fg_ayn_broker) S 1 27943 27943 0 -1 1077936448 1 2 3 4 5 6 7 8 20 0 13 0 45273578 9 10";
        final String late = "1503 (a) b) S 1 1503 1503 0 -1 1077936448 1 2 3 4 5 6 7 8 20 0 17 0 45620678 9 10";  // the numbers of processes start over
        final String twin = old.replace("27943 (", "27944 (");
        check(Policy.earlier(old, late) && !Policy.earlier(late, old) && !Policy.earlier(old, old));
        check(Policy.earlier(old, twin) && !Policy.earlier(twin, old));
        for (String bad : new String[]{null, "", "1503", "1503 (a) S 1"}) check(!Policy.earlier(bad, late) && !Policy.earlier(old, bad));

        check(Arrays.equals(Policy.typed("123456"), new String[]{"123456", ""}));
        check(Arrays.equals(Policy.typed(" 123 456 "), new String[]{"123456", ""}));
        check(Arrays.equals(Policy.typed("123456 37123"), new String[]{"123456", "37123"}));
        check(Arrays.equals(Policy.typed("012345:40001"), new String[]{"012345", "40001"}));
        for (String bad : new String[]{null, "", "12345", "1234567", "abcdef", "123456 99999", "123456 0000", "12345678901"}) check(Policy.typed(bad) == null);
        // working at a lower size: the same shape, or Live refuses it, about 1080p for a tablet, and a plan can be made
        for (int[] s : new int[][]{{1280, 720}, {1280, 960}, {1334, 750}, {1920, 1080}, {1920, 1152}, {1920, 1200}, {2400, 1080}, {2560, 1600}, {2800, 1752}, {2880, 1800}, {3040, 1904}, {3120, 1440}, {3200, 2000}, {1080, 1920}}) {
            final int[] z = Plan.smaller(s[0], s[1]);
            check(Math.abs(s[0] * (long) z[1] - s[1] * (long) z[0]) <= s[0] + s[1] && z[0] < s[0] && z[0] % 2 == 0 && z[1] % 2 == 0);
            check(z[0] * z[1] <= 3000000 && Plan.fine(z[0], z[1]).length > 0);
        }
        check(Arrays.equals(Plan.smaller(1920, 1080), new int[]{1440, 810}) && Arrays.equals(Plan.smaller(2880, 1800), new int[]{1920, 1200}));
        System.out.println("retry, expiry, code entry, which broker stays and working size ok");
    }
}
