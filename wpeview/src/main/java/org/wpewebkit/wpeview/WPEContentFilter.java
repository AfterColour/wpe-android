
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

package org.wpewebkit.wpeview;

import androidx.annotation.NonNull;

import org.wpewebkit.wpe.WebKitUserContentFilterStore;

/**
 * Rules for what pages may load and show, compiled by a {@link WPEContentFilterStore}, for
 * {@link WebView#setContentFilters}.
 */
public final class WPEContentFilter {
    private final WebKitUserContentFilterStore store;
    private long nativePtr;

    WPEContentFilter(@NonNull WebKitUserContentFilterStore store, long nativePtr) {
        this.store = store;
        this.nativePtr = nativePtr;
    }

    long getNativePtr() {
        if (nativePtr == 0)
            throw new IllegalStateException("The content filter was released");
        return nativePtr;
    }

    /** Lets go of the filter, which cannot be used any more. The pages that use it keep it. */
    public void release() {
        if (nativePtr != 0)
            store.releaseFilter(nativePtr);
        nativePtr = 0;
    }
}
