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

#include "DisplayRotation.h"

#include "JNI/JNI.h"

namespace {

class JavaCallbacks final : public JNI::Class {
public:
    JavaCallbacks()
        : JNI::Class("org/wpewebkit/wpe/services/WPEService", true)
        , m_getDisplayRotation(getStaticMethod<jint()>("getDisplayRotation"))
    {
    }

    jint getDisplayRotation() const
    {
        return m_getDisplayRotation.invoke();
    }

private:
    const JNI::StaticMethod<jint()> m_getDisplayRotation;
};

const JavaCallbacks* javaCallbacks = nullptr;

} // namespace

namespace DisplayRotation {
void initialize()
{
    javaCallbacks = new JavaCallbacks();
}
} // namespace DisplayRotation

// How far the content of the screen is turned from the natural orientation of the device, in quarter turns, as
// android.view.Display.getRotation() tells it. WebKit calls it from any thread.
// TODO NOLINTNEXTLINE(readability-identifier-naming)
extern "C" __attribute__((visibility("default"))) int wpe_android_runtime_get_display_rotation()
{
    return javaCallbacks ? javaCallbacks->getDisplayRotation() : 0;
}
