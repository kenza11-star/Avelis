/*
 * SPDX-FileCopyrightText: 2019 Sharaf Zaman <sharafzaz121@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
package org.krita.android;

import android.app.Activity;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.io.IOException;

final class ConfigsManager {
    private static final String TAG = "AVELIS_STARTUP";

    static boolean installAssets(Activity activity) {
        long start = SystemClock.elapsedRealtime();
        try {
            long updateTime = activity.getPackageManager()
                    .getPackageInfo(activity.getPackageName(), 0).lastUpdateTime;
            ApplicationInfo info = activity.getApplicationInfo();
            String[] splits = info.splitSourceDirs;
            File[] packages = new File[1 + (splits == null ? 0 : splits.length)];
            packages[0] = new File(info.sourceDir);
            for (int i = 1; i < packages.length; i++) {
                packages[i] = new File(splits[i - 1]);
            }
            PackagedAssets.Result result = PackagedAssets.install(
                    new File(activity.getFilesDir(), "share"), "1:" + updateTime, packages);
            Log.i(TAG, "Assets " + (result.alreadyInstalled ? "current" : "installed")
                    + " (" + result.copied + " copied, " + result.reused + " reused, "
                    + (SystemClock.elapsedRealtime() - start) + " ms)");
            return true;
        } catch (IOException | PackageManager.NameNotFoundException e) {
            Log.e(TAG, "Asset installation failed", e);
            return false;
        }
    }
}
