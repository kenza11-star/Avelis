/*
 * SPDX-FileCopyrightText: 2012 Boudewijn Rempt <boud@valdyas.org>
 * SPDX-License-Identifier: LGPL-2.0-or-later
 */
#ifndef KISAUTOSAVERECOVERYDIALOG_H
#define KISAUTOSAVERECOVERYDIALOG_H

#include <QDialog>
#include <QStringList>

class QListWidget;
class QPushButton;

class KisAutoSaveRecoveryDialog : public QDialog
{
    Q_OBJECT
public:
    explicit KisAutoSaveRecoveryDialog(const QStringList &filenames, QWidget *parent = nullptr);

    QStringList recoverableFiles() const;
    bool discardAllConfirmed() const { return m_discardAllConfirmed; }
    static QString autoSaveLocation();
#ifdef Q_OS_ANDROID
    static QString legacyAndroidAutoSaveLocation();
#endif

private:
    void discardAll();
    void loadVisiblePreviews();

    QListWidget *m_files;
    QPushButton *m_recover;
    bool m_discardAllConfirmed = false;
    int m_previewJobs = 0;
};

#endif
