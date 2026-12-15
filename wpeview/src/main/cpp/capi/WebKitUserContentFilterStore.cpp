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

#include "JNI/JNI.h"
#include "JNIMappings.h"
#include "Logging.h"

#include <memory>
#include <wpe/webkit.h>

DECLARE_JNI_CLASS_SIGNATURE(JNIWebKitUserContentFilterStore, "org/wpewebkit/wpe/WebKitUserContentFilterStore");
DECLARE_JNI_CLASS_SIGNATURE(
    JNIWebKitUserContentFilterStoreCallbackHolder, "org/wpewebkit/wpe/WebKitUserContentFilterStore$CallbackHolder");

namespace WebKit {

class JNIWebKitUserContentFilterStoreCallbackHolderCache final
    : public JNI::TypedClass<JNIWebKitUserContentFilterStoreCallbackHolder> {
public:
    JNIWebKitUserContentFilterStoreCallbackHolderCache()
        : JNI::TypedClass<JNIWebKitUserContentFilterStoreCallbackHolder>(true)
        , m_commitResult(getMethod<void(jlong)>("commitResult"))
    {
    }

    // Gives the filter, which the Java object releases later, or null.
    void onResult(JNIWebKitUserContentFilterStoreCallbackHolder callbackHolder, WebKitUserContentFilter* filter) const
    {
        if (m_commitResult.invoke(callbackHolder, reinterpret_cast<jlong>(filter)))
            return;
        Logging::logError("cannot call WebKitUserContentFilterStore callback result");
        if (filter)
            webkit_user_content_filter_unref(filter);
    }

private:
    const JNI::Method<void(jlong)> m_commitResult; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
};

static const JNIWebKitUserContentFilterStoreCallbackHolderCache& getJNIWebKitUserContentFilterStoreCallbackHolderCache()
{
    static const JNIWebKitUserContentFilterStoreCallbackHolderCache s_singleton;
    return s_singleton;
}

class JNIWebKitUserContentFilterStoreCache final : public JNI::TypedClass<JNIWebKitUserContentFilterStore> {
public:
    JNIWebKitUserContentFilterStoreCache()
        : JNI::TypedClass<JNIWebKitUserContentFilterStore>(true)
    {
        registerNativeMethods(
            JNI::NativeMethod<jlong(jstring)>("nativeInit", JNIWebKitUserContentFilterStoreCache::nativeInit),
            JNI::NativeMethod<void(jlong, jstring, JNIWebKitUserContentFilterStoreCallbackHolder)>(
                "nativeLoad", JNIWebKitUserContentFilterStoreCache::nativeLoad),
            JNI::NativeMethod<void(jlong, jstring, jstring, JNIWebKitUserContentFilterStoreCallbackHolder)>(
                "nativeSave", JNIWebKitUserContentFilterStoreCache::nativeSave),
            JNI::NativeMethod<void(jlong)>(
                "nativeReleaseFilter", JNIWebKitUserContentFilterStoreCache::nativeReleaseFilter));
    }

private:
    using Holder = JNI::GlobalRef<JNIWebKitUserContentFilterStoreCallbackHolder>;

    static jlong nativeInit(JNIEnv*, jobject, jstring path)
    {
        return reinterpret_cast<jlong>(webkit_user_content_filter_store_new(JNI::String(path).getContent().get()));
    }

    static void finish(gpointer userData, WebKitUserContentFilter* filter)
    {
        const std::unique_ptr<Holder> holder(static_cast<Holder*>(userData));
        getJNIWebKitUserContentFilterStoreCallbackHolderCache().onResult(holder->get(), filter);
    }

    static void nativeLoad(JNIEnv* env, jobject, jlong storePtr, jstring identifier,
        JNIWebKitUserContentFilterStoreCallbackHolder callbackHolder)
    {
        webkit_user_content_filter_store_load(
            JNI::from_jlong<WebKitUserContentFilterStore>(storePtr), JNI::String(identifier).getContent().get(),
            nullptr,
            +[](GObject* object, GAsyncResult* result, gpointer userData) {
                // A filter that was never saved, or by a WebKit that compiled them differently, is not an error.
                finish(userData,
                    webkit_user_content_filter_store_load_finish(
                        WEBKIT_USER_CONTENT_FILTER_STORE(object), result, nullptr));
            },
            new Holder(env, callbackHolder));
    }

    static void nativeSave(JNIEnv* env, jobject, jlong storePtr, jstring identifier, jstring source,
        JNIWebKitUserContentFilterStoreCallbackHolder callbackHolder)
    {
        g_autoptr(GFile) file = g_file_new_for_path(JNI::String(source).getContent().get());
        webkit_user_content_filter_store_save_from_file(
            JNI::from_jlong<WebKitUserContentFilterStore>(storePtr), JNI::String(identifier).getContent().get(), file,
            nullptr,
            +[](GObject* object, GAsyncResult* result, gpointer userData) {
                g_autoptr(GError) error = nullptr;
                auto* filter = webkit_user_content_filter_store_save_from_file_finish(
                    WEBKIT_USER_CONTENT_FILTER_STORE(object), result, &error);
                if (filter == nullptr)
                    Logging::logError("cannot compile a content filter: %s", error ? error->message : "unknown error");
                finish(userData, filter);
            },
            new Holder(env, callbackHolder));
    }

    static void nativeReleaseFilter(JNIEnv*, jobject, jlong filterPtr)
    {
        webkit_user_content_filter_unref(JNI::from_jlong<WebKitUserContentFilter>(filterPtr));
    }
};

void configureWebKitUserContentFilterStoreCallbackHolderJNIMappings()
{
    getJNIWebKitUserContentFilterStoreCallbackHolderCache();
}

void configureWebKitUserContentFilterStoreJNIMappings()
{
    static const JNIWebKitUserContentFilterStoreCache s_singleton;
}

} // namespace WebKit
