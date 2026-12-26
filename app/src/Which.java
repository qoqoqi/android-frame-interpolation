package local.fg.control;

/** This app, a test build of it (never given out), or the one for AYN and Retroid. Each is an app of its own, beside the others: nothing of them may meet on the device. */
final class Which {
    static final String KIND = "";  // build.py --beta and --ayn put their word here, in a copy
    static final boolean OWN = !KIND.isEmpty();  // not the ordinary one
    static final boolean AYN = KIND.equals("ayn");
    static final String CODE = "local.fg.control";  // the classes, the same in all
    static final String PKG = CODE + (OWN ? "." + KIND : "");
    static final String DIR = "/data/local/tmp/fg_control" + (OWN ? "_" + KIND : "");
    static final String BROKER = OWN ? "fg_" + KIND + "_broker" : "fg_broker";  // a broker ends every other one of its name
    static final String LIVE = OWN ? "fg_" + KIND + "_live" : "fg_live";
    /** Two of them on one screen would interpolate each other's pictures: this one gives way to these. */
    static final String[] FIRST = AYN ? new String[]{"fg_live", "fg_beta_live"} : OWN ? new String[]{"fg_live"} : new String[0];
    static final String MARK = "/data/local/tmp/fg_" + (OWN ? KIND + "_" : "");  // for the PC tool
    static final String KEY = "fg-control" + (OWN ? "-" + KIND : "");  // in the system's list of paired devices
    static final String TAIL = OWN ? "-" + KIND : "";  // of the names of its releases
    static final String EDITION = "ayn";  // of the engines it takes: the ones made from this branch, live/engine.txt
    static final String LIST = OWN ? KIND : EDITION;  // its name in the list of updates; that of a test build is not in it

    private Which() {
    }
}
