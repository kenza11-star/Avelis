/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef KIS_MOBILE_GALLERY_H
#define KIS_MOBILE_GALLERY_H

#include <QCache>
#include <QIcon>
#include <QSet>
#include <QThreadPool>
#include <QWidget>

class KisDocument;
class KisMainWindow;
class QLabel;
class QLineEdit;
class QListView;
class QModelIndex;
class QPushButton;
class QStandardItemModel;

class KisMobileGallery : public QWidget
{
public:
    explicit KisMobileGallery(KisMainWindow *window);
    void openNewCanvas();
    void saveArtwork(KisDocument *document);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    enum Sort { Modified, Created, Name };
    void refresh();
    void open(const QModelIndex &index);
    void newFolder();
    void showActions();
    void updateSelection();
    void filterArtwork();
    void requestVisiblePreviews();
    QString requestName(const QString &title, const QString &initial = {});
    bool insideGallery(const QString &path) const;

    KisMainWindow *m_window;
    QString m_root;
    QString m_folder;
    QLabel *m_title;
    QLabel *m_empty;
    QLineEdit *m_search;
    QPushButton *m_back;
    QPushButton *m_select;
    QPushButton *m_edit;
    QListView *m_grid;
    QStandardItemModel *m_model;
    Sort m_sort = Modified;
    QCache<QString, QIcon> m_previews;
    QSet<QString> m_loading;
    QThreadPool m_thumbnailPool;
    bool m_loggedFirstPaint = false;
};

#endif
