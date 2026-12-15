
/**
 * Copyright (C) 2024 Igalia S.L. <info@igalia.com>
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

package org.wpewebkit.wpe;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

/** Keeps compiled content filters in a directory. Used on the main thread. */
public final class WebKitUserContentFilterStore {
    /** Gets a filter, which it releases with {@link #releaseFilter} later, or 0 if there is none. */
    public interface Callback {
        void onResult(long filterPtr);
    }

    static final class CallbackHolder {
        private final Callback callback;

        CallbackHolder(@NonNull Callback callback) { this.callback = callback; }

        @Keep
        void commitResult(long filterPtr) {
            callback.onResult(filterPtr);
        }
    }

    // Lives as long as the process, as the app's one or two stores do.
    private final long mNativePtr;

    public WebKitUserContentFilterStore(@NonNull String path) { mNativePtr = nativeInit(path); }

    public void load(@NonNull String identifier, @NonNull Callback callback) {
        nativeLoad(mNativePtr, identifier, new CallbackHolder(callback));
    }

    public void save(@NonNull String identifier, @NonNull String sourcePath, @NonNull Callback callback) {
        nativeSave(mNativePtr, identifier, sourcePath, new CallbackHolder(callback));
    }

    public void releaseFilter(long filterPtr) { nativeReleaseFilter(filterPtr); }

    private native long nativeInit(@NonNull String path);
    private native void nativeLoad(long storePtr, @NonNull String identifier, @Nullable CallbackHolder callbackHolder);
    private native void nativeSave(long storePtr, @NonNull String identifier, @NonNull String sourcePath,
                                   @Nullable CallbackHolder callbackHolder);
    private native void nativeReleaseFilter(long filterPtr);
}
