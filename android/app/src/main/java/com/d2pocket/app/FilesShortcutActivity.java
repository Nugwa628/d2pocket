package com.d2pocket.app;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

/** What the launcher shortcut opens: Android clears a shortcut's task, and that would stop a setup that is copying. */
public class FilesShortcutActivity extends Activity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        startActivity(new Intent(this, SetupActivity.class));
        finish();
    }
}
