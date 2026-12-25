package local.fg.control;

public class UpdateTest {
    private static void is(Object got, Object want) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(got + " instead of " + want);
    }

    public static void main(String[] a) {
        final String at = "https://github.com/x/y/releases/tag/";
        is(Update.version(at + "v0.11"), "0.11");
        is(Update.version(at + "v1.2.3"), "1.2.3");
        for (String s : new String[]{null, "", "https://github.com/x/y/releases", at + "nightly", at + "v1", at + "v0.11-rc1", at + "v0.99999999999"}) is(Update.version(s), null);
        is(Update.beta("[{\"tag_name\":\"v0.23\"},{\"tag_name\": \"app-0.9-beta\"},{\"tag_name\":\"app-0.10-beta\"},{\"tag_name\":\"dropin-0.11-beta\"},{\"tag_name\":\"app-0.2-beta\"}]"), "0.10");
        is(Update.beta("[{\"tag_name\":\"v0.23\"},{\"body\":\"app-0.9-beta\"}]"), "0");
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
