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

import android.app.ActivityManager;
import android.app.Service;
import android.content.Intent;
import android.hardware.display.DisplayManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;
import android.util.Log;
import android.view.Display;
import android.view.Surface;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.wpewebkit.wpe.IWPEService;
import org.wpewebkit.wpe.IWPEServiceHost;

import java.util.List;

public abstract class WPEService extends Service {
    private static final String LOGTAG = "WPEService";

    // The app's process that this process serves, for the call from native code below. Each process runs one service.
    // Package-private: set from the binder inner class (avoids a synthetic accessor).
    static volatile @Nullable IWPEServiceHost currentServiceHost = null;

    // The displays of the device, for the call from native code below.
    private static volatile @Nullable DisplayManager displayManager = null;

    private final IWPEService.Stub binder = new IWPEService.Stub() {
        private IWPEServiceHost serviceHost = null;

        @Override
        @SuppressWarnings("deprecation")
        public int connect(@NonNull Bundle args, @NonNull IWPEServiceHost serviceHost) {
            Log.d(LOGTAG, "IWPEService.Stub::connect()");
            if (!isCallerTheApp())
                throw new SecurityException("Only the process of the app may use its services");
            this.serviceHost = serviceHost;
            currentServiceHost = serviceHost;

            long pid = args.getLong("pid");
            final ParcelFileDescriptor parcelFd;
            final ParcelFileDescriptor fileBroker;
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.TIRAMISU) {
                parcelFd = args.getParcelable("fd", ParcelFileDescriptor.class);
                fileBroker = args.getParcelable("fileBroker", ParcelFileDescriptor.class);
            } else {
                parcelFd = args.getParcelable("fd");
                fileBroker = args.getParcelable("fileBroker");
            }

            new Thread(() -> {
                WPEService.this.initializeServiceMain(pid, parcelFd, fileBroker);

                // Clean exit
                try {
                    serviceHost.notifyCleanExit();
                } catch (RemoteException e) {
                    Log.e(LOGTAG, "Failed to call clean exit callback", e);
                }

                System.exit(0);
            }).start();

            return -1;
        }
    };

    // Whether the call comes from the main process of the app. A web process has the same user id, so Android lets it
    // bind services too, and one that a page took over could run a network process that hands it the user's data.
    private boolean isCallerTheApp() {
        int pid = Binder.getCallingPid();
        List<ActivityManager.RunningAppProcessInfo> processes =
            getSystemService(ActivityManager.class).getRunningAppProcesses();
        if (processes == null)
            return false;
        for (ActivityManager.RunningAppProcessInfo process : processes) {
            if (process.pid == pid)
                return process.processName.equals(getApplicationInfo().processName);
        }
        return false;
    }

    // Called from native code (LocalNetwork.cpp) when Android blocks a connection to the local network, before the
    // connection is ended.
    @Keep
    private static void onLocalNetworkBlocked(@NonNull String host) {
        IWPEServiceHost serviceHost = currentServiceHost;
        if (serviceHost == null)
            return;

        try {
            serviceHost.notifyLocalNetworkBlocked(host);
        } catch (RemoteException e) {
            Log.e(LOGTAG, "Failed to tell that the local network is blocked", e);
        }
    }

    // Called from native code (DisplayRotation.cpp) while a page uses a camera, to turn its frames upright.
    @Keep
    private static int getDisplayRotation() {
        DisplayManager manager = displayManager;
        Display display = manager != null ? manager.getDisplay(Display.DEFAULT_DISPLAY) : null;
        return display != null ? display.getRotation() : Surface.ROTATION_0;
    }

    protected static native void setupNativeEnvironment(@NonNull String[] envStringsArray);
    protected static native void enterSandbox(int fileBroker);
    protected static native void initializeNativeMain(long pid, int processType, int fd);

    protected abstract void setupServiceEnvironment();
    protected abstract void initializeServiceMain(long pid, @NonNull ParcelFileDescriptor parcelFd,
                                                  @Nullable ParcelFileDescriptor fileBroker);

    @Override
    public void onCreate() {
        Log.d(LOGTAG, "onCreate()");
        super.onCreate();
        displayManager = getApplicationContext().getSystemService(DisplayManager.class);
        setupServiceEnvironment();
    }

    @Override
    public @NonNull IBinder onBind(Intent intent) {
        Log.d(LOGTAG, "onBind()");
        stopSelf();
        return binder;
    }

    @Override
    public void onDestroy() {
        Log.d(LOGTAG, "onDestroy()");
        System.exit(0);
    }
}
