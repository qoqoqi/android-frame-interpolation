package local.fg.control;

/** This app or a test build of it. The test build is an app of its own, beside this one: nothing of the two may meet on the device. It is never given out. */
final class Which {
    static final boolean BETA = false;  // build.py --beta makes it true, in a copy
    static final String CODE = "local.fg.control";  // the classes, the same in both
    static final String PKG = BETA ? CODE + ".beta" : CODE;
    static final String DIR = "/data/local/tmp/fg_control" + (BETA ? "_beta" : "");
    static final String BROKER = BETA ? "fg_beta_broker" : "fg_broker";  // a broker ends every other one of its name
    static final String LIVE = BETA ? "fg_beta_live" : "fg_live";
    static final String MARK = "/data/local/tmp/" + (BETA ? "fg_beta_" : "fg_");  // for the PC tool
    static final String EDITION = "general";  // of the engines it takes
    static final String LIST = BETA ? "beta" : EDITION;  // its name in the list of updates; that of a test build is not in it
    static final String TAIL = BETA ? "-beta" : "";  // of the names of its releases
    static final String KEY = BETA ? "fg-control-beta" : "fg-control";  // in the system's list of paired devices

    private Which() {
    }
}
