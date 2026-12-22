package local.fg.control;

public class UpdateTest {
    private static void is(Object got, Object want) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(got + " instead of " + want);
    }

    public static void main(String[] a) {
        is(Update.protectSession(true, false, 3600000), true);
        is(Update.protectSession(false, true, 599999), true);
        is(Update.protectSession(false, true, 600000), false);
        is(Update.protectSession(false, false, 0), false);
        final String at = "https://github.com/x/y/releases/tag/";
        is(Update.version(at + "v0.11"), "0.11");
        is(Update.version(at + "v1.2.3"), "1.2.3");
        for (String s : new String[]{null, "", "https://github.com/x/y/releases", at + "nightly", at + "v1", at + "v0.11-rc1", at + "v0.99999999999"}) is(Update.version(s), null);
        is(Update.newer("0.10", "0.9"), true);
        is(Update.newer("0.9", "0.10"), false);
        is(Update.newer("0.11", "0.11"), false);
        is(Update.newer("0.11.1", "0.11"), true);
        is(Update.newer("0.11", "0.11.0"), false);
        is(Update.newer("1.0", "0.99"), true);
        is(Update.newer("0.18.5.1", "0.18.5"), true);
        is(Update.newer("0.18.6", "0.18.5.1"), true);
    }
}
