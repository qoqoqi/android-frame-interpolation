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

        check(Arrays.equals(Policy.typed("123456"), new String[]{"123456", ""}));
        check(Arrays.equals(Policy.typed(" 123 456 "), new String[]{"123456", ""}));
        check(Arrays.equals(Policy.typed("123456 37123"), new String[]{"123456", "37123"}));
        check(Arrays.equals(Policy.typed("012345:40001"), new String[]{"012345", "40001"}));
        for (String bad : new String[]{null, "", "12345", "1234567", "abcdef", "123456 99999", "123456 0000", "12345678901"}) check(Policy.typed(bad) == null);
        System.out.println("retry, expiry and code entry ok");
    }
}
