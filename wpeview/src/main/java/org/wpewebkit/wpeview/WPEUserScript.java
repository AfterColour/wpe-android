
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

/** A script of the app that pages run before any of their own, for {@link WebView#setUserScripts}. */
public final class WPEUserScript {
    final String source;
    final boolean mainFrameOnly;

    /**
     * @param source The script. It runs in the world of the page, whose scripts see what it does.
     * @param mainFrameOnly Whether the frames of the page do without it.
     */
    public WPEUserScript(@NonNull String source, boolean mainFrameOnly) {
        this.source = source;
        this.mainFrameOnly = mainFrameOnly;
    }
}
