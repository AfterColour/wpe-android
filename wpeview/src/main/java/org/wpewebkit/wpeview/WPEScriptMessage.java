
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

import org.wpewebkit.wpe.WebKitWebView;

/**
 * A message that a script sends to the app with {@code window.webkit.messageHandlers.<name>.postMessage()}, whose
 * promise waits for the answer, as {@link WebPage#setScriptMessageHandler} tells.
 */
public final class WPEScriptMessage {
    /** Gets the messages of the scripts, on the main thread. */
    public interface Handler {
        void onMessage(@NonNull WebPage page, @NonNull WPEScriptMessage message);
    }

    private final String body;
    private final WebKitWebView.ScriptMessageReply reply;

    // Only WPEView makes messages.
    WPEScriptMessage(@NonNull String body, @NonNull WebKitWebView.ScriptMessageReply reply) {
        this.body = body;
        this.reply = reply;
    }

    /** What the script sent, as a string. */
    @NonNull
    public String getBody() {
        return body;
    }

    /**
     * Settles the promise of the script with {@code answer}, at once or later, from any thread. Each message is to be
     * answered once, as it stays in memory until then, also when its document is gone. Later answers do nothing.
     */
    public void respond(@Nullable String answer) { reply.respond(answer); }
}
