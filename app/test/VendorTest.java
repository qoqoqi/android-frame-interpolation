package local.fg.control;

/** Which devices the root service is asked on, and with what. Needs android.jar, so app/build.py runs it and tools/test.sh does not. */
public class VendorTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        // the root service is used on AYN and Retroid devices only; a brand of the chip maker, or a name that only contains one, is none
        for (String m : new String[]{"ayn", "AYN", " Moorechip ", "Retroid", "GoRetroid"}) check(Root.maker(m));
        for (String m : new String[]{null, "", "unknown", "qti", "qualcomm", "samsung", "Xiaomi", "AYANEO", "aynx", "not ayn", "ANBERNIC", "OPPO"}) check(!Root.maker(m));
        final String apk = "/data/app/~~0123456789012345678901==/" + Which.PKG + "-0123456789012345678901==/base.apk";
        check(Vendor.start(apk).length() <= Root.LONGEST && Vendor.start("/data/app/a b.apk") == null && Vendor.start("/data/a;reboot") == null);
        System.out.println("root service: whom and what ok");
    }
}
