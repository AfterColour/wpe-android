/**
 * Copyright (C) 2022 Igalia S.L. <info@igalia.com>
 *   Author: Zan Dobersek <zdobersek@igalia.com>
 *   Author: Fernando Jimenez Moreno <fjimenez@igalia.com>
 *   Author: Loïc Le Page <llepage@igalia.com>
 *   Author: Jani Hautakangas <jani@igalia.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

package org.wpewebkit.wpe.services;

import android.app.Application;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.freedesktop.gstreamer.GStreamer;
import org.wpewebkit.wpe.WPEProcessType;

import java.io.File;
import java.io.FileInputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Properties;

public class WebProcessService extends WPEService {
    private static final String LOGTAG = "WPEWebProcess";

    private static @NonNull File getGStreamerRegistry(@NonNull Context context) {
        return new File(context.getCacheDir(), "registry.bin");
    }

    /**
     * Copies the assets that web processes need, if the copies are not there yet. The first web process after an
     * install or update of the app does this too, but then the page waits for it. An app can do it earlier, for example
     * when it gets ACTION_MY_PACKAGE_REPLACED. It takes a while, so don't call it on the main thread.
     */
    public static void installAssets(@NonNull Context context) {
        // GST_REGISTRY_UPDATE=no below makes GStreamer trust its registry of plugins, so it goes with the plugins.
        ServiceUtils.installAssets(context, context.getAssets(), "gstreamer-1.0", true, getGStreamerRegistry(context));
        ServiceUtils.installAssets(context, context.getAssets(), "fontconfig", false);
    }

    @Override
    protected void setupServiceEnvironment() {
        // To debug the sub-process with Android Studio (Java and native code), you must:
        // 1- Uncomment the following instruction to wait for the debugger before loading native code.
        // 2- Force the dual debugger (Java + Native) in Run/Debug configuration (the automatic detection won't work).
        // 3- Launch the application (:tools:minibrowser for example).
        // 4- Click on "Attach Debugger to Android Process" and select this service process from the list.

        // android.os.Debug.waitForDebugger();

        Context context = getApplicationContext();
        installAssets(context);

        List<String> envStrings = new ArrayList<>();
        envStrings.add("FONTCONFIG_PATH");
        envStrings.add(new File(context.getFilesDir(), "fontconfig").getAbsolutePath());

        String gstreamerPluginPath = new File(context.getFilesDir(), "gstreamer-1.0").getAbsolutePath();
        envStrings.add("GST_PLUGIN_PATH");
        envStrings.add(gstreamerPluginPath);
        envStrings.add("GST_PLUGIN_SYSTEM_PATH");
        envStrings.add(gstreamerPluginPath);
        // GStreamer ranks Android's audio decoders (amcaudiodec) above its own, but amcaudiodec outputs nothing
        // for Opus (https://gitlab.freedesktop.org/gstreamer/gstreamer/-/issues/1208), aborts on Vorbis, and
        // aborts whenever Android's decoder fails, as it does for FLAC with six channels or a broken file.
        // Audio is cheap to decode in software.
        envStrings.add("GST_PLUGIN_FEATURE_RANK");
        envStrings.add("opusdec:MAX,vorbisdec:MAX,flacdec:MAX,mpg123audiodec:MAX,avdec_aac:MAX,avdec_aac_latm:MAX,"
                       + "amrnbdec:MAX,amrwbdec:MAX");

        envStrings.add("GIO_EXTRA_MODULES");
        envStrings.add(new File(context.getFilesDir(), "gio").getAbsolutePath());

        ApplicationInfo appInfo = context.getApplicationInfo();
        envStrings.add("LD_LIBRARY_PATH");
        envStrings.add(appInfo.nativeLibraryDir);
        envStrings.add("LIBRARY_PATH");
        envStrings.add(appInfo.nativeLibraryDir);

        String cachePath = context.getCacheDir().getAbsolutePath();
        int processSlot = Integer.parseInt(Application.getProcessName().replaceAll(".*[^0-9]", ""));
        String temporaryPath = ServiceUtils.getWebProcessFolder(context, processSlot).getAbsolutePath();
        envStrings.add("XDG_CACHE_HOME");
        envStrings.add(cachePath);

        envStrings.add("GST_REGISTRY");
        envStrings.add(getGStreamerRegistry(context).getAbsolutePath());
        envStrings.add("GST_REGISTRY_UPDATE");
        envStrings.add("no");
        envStrings.add("GST_REGISTRY_REUSE_PLUGIN_SCANNER");
        envStrings.add("no");

        String filesPath = context.getFilesDir().getAbsolutePath();
        envStrings.add("HOME");
        envStrings.add(filesPath);
        envStrings.add("XDG_DATA_DIRS");
        envStrings.add(filesPath);
        envStrings.add("XDG_CONFIG_DIRS");
        envStrings.add(filesPath);
        envStrings.add("XDG_CONFIG_HOME");
        envStrings.add(filesPath);
        envStrings.add("XDG_DATA_HOME");
        envStrings.add(filesPath);
        envStrings.add("WEBKIT_INJECTED_BUNDLE_PATH");
        envStrings.add(new File(context.getFilesDir(), "injected-bundles").getAbsolutePath());
        // TODO: Move elsewhere than the injected bundle path.
        envStrings.add("WEBKIT_INSPECTOR_RESOURCES_PATH");
        envStrings.add(new File(context.getFilesDir(), "injected-bundles").getAbsolutePath());

        if ((appInfo.flags & ApplicationInfo.FLAG_DEBUGGABLE) == ApplicationInfo.FLAG_DEBUGGABLE) {
            String gstDebugLevels = "*:FIXME";

            if (Environment.getExternalStorageState().equals(Environment.MEDIA_MOUNTED)) {
                File externalFilesDir = context.getExternalFilesDir(null);
                if (externalFilesDir != null && (externalFilesDir.exists() || externalFilesDir.mkdirs())) {

                    File gstreamerProps = new File(externalFilesDir, "gstreamer.props");
                    if (gstreamerProps.exists()) {

                        Properties props = new Properties();
                        try (FileInputStream in = new FileInputStream(gstreamerProps)) {
                            props.load(in);
                        } catch (Exception e) {
                            Log.w(LOGTAG, "Cannot read gstreamer.props file", e);
                        }

                        gstDebugLevels = props.getProperty("debugLevels", gstDebugLevels);

                        String noColor = props.getProperty("noColor");
                        if (noColor != null && noColor.compareToIgnoreCase("true") == 0) {
                            envStrings.add("GST_DEBUG_NO_COLOR");
                            envStrings.add("1");
                        }

                        String dumpDotDirFolder = props.getProperty("dumpDotDir");
                        if (dumpDotDirFolder != null && !dumpDotDirFolder.isEmpty()) {
                            File dumpDotDir = new File(externalFilesDir, dumpDotDirFolder);
                            if (dumpDotDir.exists() || dumpDotDir.mkdirs()) {
                                envStrings.add("GST_DEBUG_DUMP_DOT_DIR");
                                envStrings.add(dumpDotDir.getAbsolutePath());
                            }
                        }
                    }
                }
            }

            envStrings.add("GST_DEBUG");
            envStrings.add(gstDebugLevels);
        }

        setupNativeEnvironment(envStrings.toArray(new String[envStrings.size()]));

        try {
            GStreamer.init(getApplicationContext());
        } catch (Exception e) {
            Log.w(LOGTAG,
                  "Cannot initialize GStreamer JNI interface, multimedia hardware acceleration will be disabled", e);
        }

        // After GStreamer, which points some of these to the cache folder. The sandbox keeps that out of reach.
        setupNativeEnvironment(new String[] {"TMP", temporaryPath, "TEMP", temporaryPath, "TMPDIR", temporaryPath,
                                             "WPE_SHELL_MEDIA_DISK_CACHE_PATH", temporaryPath, "XDG_RUNTIME_DIR",
                                             temporaryPath});
    }

    @Override
    protected void initializeServiceMain(long pid, @NonNull ParcelFileDescriptor parcelFd,
                                         @Nullable ParcelFileDescriptor fileBroker) {
        Log.d(LOGTAG,
              "initializeServiceMain() pid: " + pid + ", fd: " + parcelFd + ", native value: " + parcelFd.getFd());
        if (fileBroker == null)
            throw new IllegalStateException("A web process runs no page without its sandbox");
        enterSandbox(fileBroker.detachFd());
        initializeNativeMain(pid, WPEProcessType.WebProcess.getValue(), parcelFd.detachFd());
    }
}
