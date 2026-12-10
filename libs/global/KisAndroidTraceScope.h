// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include <android/trace.h>
#endif

class KisAndroidTraceScope
{
public:
#ifdef Q_OS_ANDROID
    explicit KisAndroidTraceScope(const char *section)
        : m_enabled(ATrace_isEnabled())
    {
        if (m_enabled) {
            ATrace_beginSection(section);
        }
    }

    ~KisAndroidTraceScope()
    {
        if (m_enabled) {
            ATrace_endSection();
        }
    }
#else
    explicit KisAndroidTraceScope(const char *) {}
#endif
    Q_DISABLE_COPY(KisAndroidTraceScope)

private:
#ifdef Q_OS_ANDROID
    const bool m_enabled;
#endif
};
