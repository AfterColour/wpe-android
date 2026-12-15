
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
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;

import org.wpewebkit.wpe.WebKitUserContentFilterStore;

import java.io.File;

/**
 * Compiles rules for what pages may load and show, and keeps them compiled in a directory of the app, so that the app
 * compiles them once and loads them quickly each time it starts. The rules are WebKit's content blocker rules, a JSON
 * array of triggers and actions, as content blockers for Safari use. WebKit applies them without running any script.
 *
 * <p>The app makes one store for a directory and keeps it. A {@link WebContext} must exist before the first store is
 * made, as it loads WebKit.
 */
@UiThread
public final class WPEContentFilterStore {
    private final WebKitUserContentFilterStore store;

    public WPEContentFilterStore(@NonNull File directory) {
        store = new WebKitUserContentFilterStore(directory.getAbsolutePath());
    }

    /**
     * Loads the filter that was compiled with the name.
     * @param name The name of the filter, as given to {@link #compile}.
     * @param callback Gets the filter on the main thread, or null if there is none, or another version of WebKit
     *                 compiled it in a way that this one cannot read.
     */
    public void load(@NonNull String name, @NonNull WPECallback<WPEContentFilter> callback) {
        store.load(name, ptr -> callback.onResult(filter(ptr)));
    }

    /**
     * Compiles the rules in a file and keeps the result under the name, in place of any filter kept under it before.
     * Takes seconds for tens of thousands of rules, on a thread of its own.
     * @param name The name to keep the filter under.
     * @param rules The file with the rules, which is not used after the callback.
     * @param callback Gets the filter on the main thread, or null if the rules are not valid or cannot be written.
     */
    public void compile(@NonNull String name, @NonNull File rules, @NonNull WPECallback<WPEContentFilter> callback) {
        store.save(name, rules.getAbsolutePath(), ptr -> callback.onResult(filter(ptr)));
    }

    private @Nullable WPEContentFilter filter(long ptr) { return ptr != 0 ? new WPEContentFilter(store, ptr) : null; }
}
