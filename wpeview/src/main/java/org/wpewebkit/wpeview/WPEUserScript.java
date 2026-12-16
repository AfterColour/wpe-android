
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

import java.util.Collection;
import java.util.Collections;

/** A script of the app that pages run, for {@link WebView#setUserScripts}. */
public final class WPEUserScript {
    final String source;
    final boolean mainFrameOnly;
    final boolean atDocumentEnd;
    final @Nullable String worldName;
    final String[] allowed;
    final String[] blocked;

    /**
     * A script that each document runs before any of its own.
     *
     * @param source The script. It runs in the world of the page, whose scripts see what it does.
     * @param mainFrameOnly Whether the frames of the page do without it.
     */
    public WPEUserScript(@NonNull String source, boolean mainFrameOnly) {
        this(source, mainFrameOnly, false, null, Collections.emptyList(), Collections.emptyList());
    }

    /**
     * @param source The script.
     * @param mainFrameOnly Whether the frames of the page do without it.
     * @param atDocumentEnd Whether it runs once the document is parsed, and not before any script of the document.
     * @param worldName The world it runs in, which sees the document but not the scripts of the page, nor they it, as
     *     {@link WebPage#callAsyncJavascriptFunction} takes it, or null for the world of the page.
     * @param allowed Patterns of the addresses of the documents that run it, such as {@code https://*.example.com/*},
     *     or none for all of them. A host has no port, and one that starts with {@code *.} also names its domain.
     * @param blocked Patterns of the addresses of those that do not.
     */
    public WPEUserScript(@NonNull String source, boolean mainFrameOnly, boolean atDocumentEnd,
                         @Nullable String worldName, @NonNull Collection<String> allowed,
                         @NonNull Collection<String> blocked) {
        this.source = source;
        this.mainFrameOnly = mainFrameOnly;
        this.atDocumentEnd = atDocumentEnd;
        this.worldName = worldName;
        this.allowed = allowed.toArray(new String[0]);
        this.blocked = blocked.toArray(new String[0]);
    }
}
