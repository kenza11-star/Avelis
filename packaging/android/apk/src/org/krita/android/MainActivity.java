/*
 * This file is part of the KDE project
 * SPDX-FileCopyrightText: 2019 Sharaf Zaman <sharafzaz121@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

package org.krita.android;

import android.annotation.SuppressLint;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.app.ForegroundServiceStartNotAllowedException;
import android.app.ServiceStartNotAllowedException;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.Trace;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.ViewConfiguration;

import androidx.annotation.RequiresApi;

import java.util.List;

import org.libsdl.app.SDLAudioManager;
import org.qtproject.qt5.android.QtNative;
import org.qtproject.qt5.android.bindings.QtActivity;


public class MainActivity extends QtActivity {

    private static final String TAG = "krita.MainActivity";
    private static final String STARTUP_TAG = "AVELIS_STARTUP";
    private boolean haveLibsLoaded = false;
    private boolean serviceStarted = false;
    private boolean inFullScreen = false;

    // Qt draws nothing until the main window exists, so without this the user
    // only sees a black screen while plugins and resources are loading.
    private static final long STARTUP_POLL_MS = 100;
    private final Handler startupHandler = new Handler(Looper.getMainLooper());
    private AlertDialog startupDialog = null;
    private long startupBegin = 0;

    private final Runnable startupPoll = new Runnable() {
        @Override
        public void run() {
            if (startupDialog == null) {
                return;
            }
            if (isMainWindowLoaded()) {
                dismissStartupDialog();
                Log.i(STARTUP_TAG, "Startup dialog dismissed ("
                        + (SystemClock.elapsedRealtime() - startupBegin) + " ms)");
                return;
            }
            startupHandler.postDelayed(this, STARTUP_POLL_MS);
        }
    };

    @Override
    @SuppressLint("MissingSuperCall")
    public void onCreate(Bundle savedInstanceState) {
        long activityBegin = SystemClock.elapsedRealtime();
        super.QT_ANDROID_DEFAULT_THEME = "DefaultTheme";

        // we have to do this before loading main()
        Intent i = getIntent();
        String uri = getUri(i);
        if (uri != null) {
            // this will be passed as a command line argument to main()
            i.putExtra("applicationArguments", uri);
        }

        SDLAudioManager.initialize();
        SDLAudioManager.setContext(this);

        super.onCreate(savedInstanceState);
        Log.i(STARTUP_TAG, "QtActivity.onCreate returned ("
                + (SystemClock.elapsedRealtime() - activityBegin) + " ms, recreated="
                + (savedInstanceState != null) + ")");
        Log.i(TAG, "TouchSlop: " + ViewConfiguration.get(this).getScaledTouchSlop());
        Log.i(TAG, "LibsLoaded");
        haveLibsLoaded = true;
    }

    @Override
    public void onStart() {
        super.onStart();

        // unlike onCreate where we did this before, this method is called several times throughout the
        // lifecycle of our app, but we intend to run this method only once (and in "Foreground").
        if (!serviceStarted) {
            serviceStarted  = true;
            showStartupDialog();
            // Keep the service started so in an unfortunate case where we're not allowed to start a
            // foreground service, we can try to continue without it.
            Intent docSaverServiceIntent = new Intent(this, DocumentSaverService.class);
            startService(docSaverServiceIntent);
        }
    }

    private void showStartupDialog() {
        if (isMainWindowLoaded()) {
            return;
        }
        try {
            startupDialog = new AlertDialog.Builder(this, AlertDialog.THEME_DEVICE_DEFAULT_DARK)
                    .setTitle("Avelis")
                    .setMessage(org.krita.R.string.avelis_starting)
                    .setView(new android.widget.ProgressBar(this))
                    .create();
            startupDialog.setCanceledOnTouchOutside(false);
            startupDialog.setOnCancelListener(dialog -> dismissStartupDialog());
            startupDialog.show();
            startupBegin = SystemClock.elapsedRealtime();
            startupHandler.postDelayed(startupPoll, STARTUP_POLL_MS);
        } catch (Exception e) {
            Log.e(TAG, "Failed to show startup dialog", e);
            startupDialog = null;
        }
    }

    private boolean isMainWindowLoaded() {
        try {
            return JNIWrappers.hasMainWindowLoaded();
        } catch (UnsatisfiedLinkError e) {
            return false;
        }
    }

    private void dismissStartupDialog() {
        startupHandler.removeCallbacks(startupPoll);
        if (startupDialog != null) {
            try {
                startupDialog.dismiss();
            } catch (Exception e) {
                Log.e(TAG, "Failed to dismiss startup dialog", e);
            }
            startupDialog = null;
        }
    }

    @Override
    protected void onNewIntent (Intent intent) {
        String uri = getUri(intent);
        if (uri != null) {
            JNIWrappers.openFileFromIntent(uri);
        }

        super.onNewIntent(intent);
    }

    @SuppressWarnings("unused") // called from Qt
    public boolean shareArtwork(String path) {
        final Uri uri;
        try {
            uri = path.startsWith("content://") ? Uri.parse(path) : ArtworkShareProvider.shareUri(this, path);
        } catch (java.io.IOException e) {
            Log.w(TAG, "Artwork is unavailable for sharing", e);
            return false;
        }
        runOnUiThread(() -> {
            Intent share = new Intent(Intent.ACTION_SEND)
                    .setType("application/x-krita")
                    .putExtra(Intent.EXTRA_STREAM, uri)
                    .setClipData(ClipData.newRawUri("Avelis artwork", uri))
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            try {
                startActivity(Intent.createChooser(share, ""));
            } catch (ActivityNotFoundException | SecurityException e) {
                Log.w(TAG, "Could not open the artwork chooser", e);
                android.widget.Toast.makeText(this, org.krita.R.string.avelis_share_unavailable,
                        android.widget.Toast.LENGTH_SHORT).show();
            }
        });
        return true;
    }

    private String getUri(Intent intent) {
        if (intent != null) {
            Uri fileUri = intent.getData();
            if (fileUri != null) {
                return fileUri.toString();
            }
        }
        return null;
    }

    @Override
    public void onPause() {
        super.onPause();
        // onPause() _is_ called when the app starts. If the native lib
        // isn't loaded, it crashes.
        if (haveLibsLoaded) {
            synchronized(this) {
                startServiceGeneric(DocumentSaverService.START_SAVING);
            }
        }
    }

    void startServiceGeneric(final String action) {
        Intent intent = new Intent(this, DocumentSaverService.class);
        intent.putExtra(action, true);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            startForegroundServiceS(intent);
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startForegroundService(intent);
        } else {
            startService(intent);
        }
    }

    @RequiresApi(api = Build.VERSION_CODES.S)
    void startForegroundServiceS(Intent intent) {
        try {
            try {
                startForegroundService(intent);
            } catch (ForegroundServiceStartNotAllowedException e) {
                Log.w(TAG, "ForegroundServiceStartNotAllowedException: " + e);

                // The service is already running, so maybe try saving without trying to put it in
                // foreground. According to docs we should have a couple of minutes of runtime.
                startService(intent);
            }
        } catch (ServiceStartNotAllowedException e) {
            // We may not be allowed to start a background service either,
            // probably because onPause is called on an already-paused
            // application that is beyond the "couple of minutes" cutoff.
            Log.w(TAG, "ServiceStartNotAllowedException: " + e);
        }
    }

    @Override
    public void onDestroy() {
        // Docs say: this method will not be called if the activity's hosting process
        // is killed. This means, for us that the service has been stopped.

        Log.i(TAG, "[onDestroy]");
        dismissStartupDialog();
        startServiceGeneric(DocumentSaverService.KILL_PROCESS);

        super.onDestroy();
    }

    @Override
    public boolean onKeyUp(final int keyCode, final KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_BACK) {
            if (!isMainWindowLoaded()) {
                // back button was pressed during splash screen, letting this
                // propagate leaves native side in an undefined state. So, it's
                // best we finish the activity here.
                finish();
            }
        }

        return super.onKeyUp(keyCode, event);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        // We manually pass these events to the QPA Android because,
        // android doesn't send events of type other than SOURCE_CLASS_POINTER
        // to the view which was just tapped. So, this view will never get to
        // QtSurface, because it doesn't claim focus.
        if (event.isFromSource(InputDevice.SOURCE_TOUCHPAD)) {
            return QtNative.getInputEventDispatcher().sendGenericMotionEvent(event, event.getDeviceId());
        }
        return super.onGenericMotionEvent(event);
    }

    public void onUserInteraction() {
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        Trace.beginSection("Avelis: Android touch dispatch");
        try {
            return super.dispatchTouchEvent(event);
        } finally {
            Trace.endSection();
        }
    }

    public boolean copyAssets() {
        // Native main calls this after Qt has loaded the application's libraries.
        SDLAudioManager.nativeSetupJNI();
        return ConfigsManager.installAssets(this);
    }

    public boolean isInFullScreen() {
        return inFullScreen;
    }

    public void setFullScreenOnUiThread(boolean fullScreen) {
        if (fullScreen != inFullScreen) {
            runOnUiThread(() -> trySetFullScreen(fullScreen));
        }
    }

    private void trySetFullScreen(boolean fullScreen) {
        try {
            setFullScreen(fullScreen);
            inFullScreen = fullScreen;
        } catch (Exception | UnsatisfiedLinkError e) {
            Log.e(TAG, "Failed to set fullscreen " + fullScreen, e);
        }
    }

    public static int getLongPressTimeout() {
        try {
            return ViewConfiguration.get(QtNative.activity()).getLongPressTimeout();
        } catch (Exception|UnsatisfiedLinkError e) {
            Log.e(TAG, "Exception getting long press timeout", e);
            return 500;
        }
    }

    public static boolean looksLikeXiaomiDevice() {
        return containsXiaomi(Build.BRAND) || containsXiaomi(Build.MANUFACTURER);
    }

    private static boolean containsXiaomi(String s) {
        return s != null && s.toLowerCase().contains("xiaomi");
    }

    public ApplicationExitInfo getLastApplicationExitInfo() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                ActivityManager activityManager = getSystemService(ActivityManager.class);
                if (activityManager != null) {
                    List<ApplicationExitInfo> exitReasons =
                        activityManager.getHistoricalProcessExitReasons(null, 0, 1);
                    if (exitReasons != null && !exitReasons.isEmpty()) {
                        return exitReasons.get(0);
                    }
                }
            } catch (Exception e) {
                Log.e(TAG, "Exception getting last application exit info", e);
            }
        }
        return null;
    }

    public static boolean isLowMemoryKillReportSupported() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                return ActivityManager.isLowMemoryKillReportSupported();
            } catch (Exception e) {
                Log.e(TAG, "Exception getting low memory kill report support", e);
            }
        }
        return false;
    }

    public void showScalingDialog(double currentScale, double defaultScale, boolean showOnStartup, boolean canShowOnStartup) {
        QtNative.activity().runOnUiThread(() -> {
            ScalingDialog scalingDialog = new ScalingDialog(this, currentScale, defaultScale, showOnStartup, canShowOnStartup);
            scalingDialog.show();
        });
    }
}
