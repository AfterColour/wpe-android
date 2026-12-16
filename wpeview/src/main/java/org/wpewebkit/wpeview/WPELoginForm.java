/**
 * Copyright (C) 2026 Igalia S.L.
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

import android.graphics.Rect;

import androidx.annotation.IntDef;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.wpewebkit.wpe.WebKitWebView;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * A login form of a page, as WebKit finds it, for an app that keeps the passwords of its users itself. It has the
 * values that the fields had when WebKit told of it. {@link WebView#setLoginFormListener} gives the forms of a page,
 * and
 * {@link WebView#fillLoginForm} fills one.
 */
public final class WPELoginForm {
    /** The field is for the user name, an email address or the like. */
    public static final int ROLE_USERNAME = WebKitWebView.LOGIN_FORM_FIELD_ROLE_USERNAME;
    /** The field is for the password that the user has. */
    public static final int ROLE_PASSWORD = WebKitWebView.LOGIN_FORM_FIELD_ROLE_PASSWORD;
    /** The field is for a new password, of a form to sign up or to change the password. */
    public static final int ROLE_NEW_PASSWORD = WebKitWebView.LOGIN_FORM_FIELD_ROLE_NEW_PASSWORD;

    @IntDef({ROLE_USERNAME, ROLE_PASSWORD, ROLE_NEW_PASSWORD})
    @Retention(RetentionPolicy.SOURCE)
    public @interface Role {}

    /** Hears of the login forms of the page that a {@link WebView} shows. */
    public interface Listener {
        /**
         * A field of a login form got the focus, or the values or the places of its fields changed. Null when no
         * field of a login form has the focus.
         */
        void onLoginFormFocused(@NonNull WebView view, @Nullable WPELoginForm form);
        /** The page is about to submit a login form, with these values. Whether the site takes them is not known. */
        void onLoginFormSubmitted(@NonNull WebView view, @NonNull WPELoginForm form);
    }

    /** A field of the form. */
    public static final class Field {
        final long id;
        private final @Role int role;
        private final @NonNull String value;
        private final @NonNull Rect bounds;

        Field(@NonNull WebKitWebView.LoginForm.Field field) {
            id = field.id;
            role = field.role;
            value = field.value;
            bounds = new Rect(field.bounds);
        }

        public @Role int getRole() { return role; }
        public @NonNull String getValue() { return value; }
        /** Returns the place of the field, in pixels of the view. */
        public @NonNull Rect getBounds() { return new Rect(bounds); }
    }

    private final @NonNull String origin;
    private final @NonNull List<Field> fields;
    private final int focusedField;

    WPELoginForm(@NonNull WebKitWebView.LoginForm form) {
        origin = form.origin;
        List<Field> list = new ArrayList<>(form.fields.size());
        for (WebKitWebView.LoginForm.Field field : form.fields)
            list.add(new Field(field));
        fields = Collections.unmodifiableList(list);
        focusedField = form.focusedField;
    }

    /**
     * Returns the origin of the frame that has the form, as {@code https://example.com}. It can be another one than
     * that of the page, and only passwords of this one belong in the form.
     */
    public @NonNull String getOrigin() { return origin; }

    public @NonNull List<Field> getFields() { return fields; }

    /** Returns the field that has the focus, or null if none has, as in a form that is submitted. */
    public @Nullable Field getFocusedField() { return focusedField >= 0 ? fields.get(focusedField) : null; }
}
