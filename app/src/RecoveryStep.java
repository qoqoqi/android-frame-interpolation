package local.fg.control;

/** The next user action, not the reason a running broker stopped. Independent of auto-reconnect policy. */
enum RecoveryStep {
    LIVE("연결 유지 중", "Connected"), BUSY("연결하는 중", "Connecting"), REGISTER("등록하기", "Register"), USB("USB 디버깅 설정", "USB debugging"),
    WIFI("와이파이 선택", "Choose Wi-Fi"), RETRY("지금 연결", "Connect now");

    private final String korean, english;
    RecoveryStep(String korean, String english) { this.korean = korean; this.english = english; }

    String label() { return Lang.t(korean, english); }

    static RecoveryStep choose(boolean live, boolean busy, boolean registered, boolean usb, boolean wifi) {
        if (live) return LIVE;  // a healthy broker does not need Wi-Fi, a new registration, or a retry
        if (busy) return BUSY;
        if (!registered) return REGISTER;
        if (!usb) return USB;
        return wifi ? RETRY : WIFI;
    }
}
