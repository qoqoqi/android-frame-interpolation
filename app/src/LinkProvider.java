package local.fg.control;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;

/** The door through which the broker hands over its binder. */
public class LinkProvider extends ContentProvider {
    @Override
    public boolean onCreate() {
        Link.init(getContext());
        Update.cancelOld(getContext());
        return true;
    }

    @Override
    public Bundle call(String method, String arg, Bundle x) {
        final int uid = Binder.getCallingUid();
        if (uid != 2000 && uid != 0) throw new SecurityException();
        if ("broker".equals(method) && x != null) Link.connected(x.getBinder("broker"));
        return null;
    }

    @Override public Cursor query(Uri u, String[] p, String s, String[] a, String o) { return null; }
    @Override public String getType(Uri u) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { return null; }
    @Override public int delete(Uri u, String s, String[] a) { return 0; }
    @Override public int update(Uri u, ContentValues v, String s, String[] a) { return 0; }
}
