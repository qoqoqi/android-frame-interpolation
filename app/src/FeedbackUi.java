package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.widget.Toast;

/** Feedback actions: diagnostics collection off the UI thread, explicit form consent, and clipboard cleanup. */
final class FeedbackUi {
    private FeedbackUi() {}

    /** Shows what would go into the feedback form, then opens it filled in. Google gets it when the form opens, so this asks first. */
    static void open(Activity activity, Handler main) {
        new Thread(() -> {
            final String r = ConnectionDiagnostics.report(activity.getApplicationContext());
            main.post(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                new AlertDialog.Builder(activity).setTitle(t("이 내용을 채워 설문지를 열까요?", "Open the form with this filled in?"))
                        .setMessage(t("설문지가 열릴 때 아래 내용이 구글로 전달됩니다. 답은 설문지에서 제출을 눌러야 들어갑니다.\n\n", "When the form opens, the content below goes to Google. It counts as an answer only when you submit the form. It is written in Korean for the maker of the app: device, screen, app settings, connection state and recent errors.\n\n") + r)
                        .setPositiveButton(t("열기", "Open"), (d, w) -> {
                            String said = "";
                            try {
                                activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(Feedback.address(Feedback.FORM, Feedback.DEVICE, Feedback.DIAG,
                                        versions(activity), r, DiagnosticText.logStart(r)))));
                            } catch (ActivityNotFoundException e) {
                                said = t("브라우저가 없습니다.", "No browser found.");
                            } catch (java.io.IOException e) {  // packing into memory: cannot happen
                                said = t("설문지를 열지 못했습니다: ", "Could not open the form: ") + e.getMessage();
                            }
                            if (!said.isEmpty()) Toast.makeText(activity, said, Toast.LENGTH_LONG).show();
                        })
                        .setNegativeButton(t("취소", "Cancel"), null).show();
            });
        }).start();
    }

    /** Copies the diagnostics and, for `issue`, opens the form for a new issue filled in with them. Nothing is sent from here. */
    static void copy(Activity activity, Handler main, boolean issue) {
        new Thread(() -> {
            final String r = ConnectionDiagnostics.report(activity.getApplicationContext());
            final Uri to = issue ? form(activity, r) : null;
            main.post(() -> {
                activity.getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText(t("진단 정보", "Diagnostics"), r));
                // It is for pasting once, not for keeping: clear it later if it is still ours.
                main.postDelayed(() -> {
                    final ClipboardManager cm = activity.getSystemService(ClipboardManager.class);
                    final ClipData clip = cm.getPrimaryClip();
                    if (clip != null && clip.getItemCount() > 0 && r.equals(String.valueOf(clip.getItemAt(0).getText()))) cm.clearPrimaryClip();
                }, 10 * 60 * 1000);
                String said = issue ? t("전체 기록을 복사해 두었습니다. 진단 정보 칸이 비었거나 앞부분이 빠졌으면 붙여 넣으세요.", "The full log has been copied. Paste it if the diagnostics field is empty or its beginning is missing.") : t("복사했습니다.", "Copied.");
                try {
                    if (issue) activity.startActivity(new Intent(Intent.ACTION_VIEW, to));
                } catch (ActivityNotFoundException e) {
                    said = t("브라우저가 없습니다. 진단 정보를 복사했습니다.", "No browser found. The diagnostics have been copied.");
                }
                Toast.makeText(activity, said, Toast.LENGTH_LONG).show();
            });
        }).start();
    }

    /** What the maker needs to know first. In Korean, as the whole report. */
    private static String versions(Activity activity) {
        return Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", 앱 " + (Which.EDITION.equals("general") ? "" : Which.EDITION.toUpperCase(java.util.Locale.ROOT) + " ") + Update.installed(activity) + ", " + Packs.label();
    }

    private static Uri form(Activity activity, String report) {
        final int log = DiagnosticText.logStart(report);
        final String head = report.substring(0, log);
        String tail = report.substring(log), cut = "";
        for (; ; ) {  // GitHub forgets a longer one while the user logs in: the oldest lines go first
            final Uri u = Uri.parse("https://github.com/qoqoqi/android-frame-interpolation/issues/new").buildUpon().appendQueryParameter("template", "problem.yml")
                    .appendQueryParameter("title", Build.MODEL + ": ").appendQueryParameter("device", versions(activity))
                    .appendQueryParameter("diag", head + cut + tail).build();
            final int line = tail.indexOf('\n');
            if (u.toString().length() < 4500 || line < 0) return u;
            tail = tail.substring(line + 1);
            cut = "(앞부분 생략)\n";
        }
    }
}
