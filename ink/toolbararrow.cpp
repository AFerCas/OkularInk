/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "toolbararrow.h"

#include <QEvent>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QToolBar>
#include <QToolButton>

namespace
{
class Arrow : public QObject
{
public:
    explicit Arrow(QToolButton *button)
        : QObject(button)
        , m_button(button)
    {
        button->installEventFilter(this);
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        // the toolbar sets its own icon again whenever it is laid out anew
        if (event->type() == QEvent::Paint) {
            const QColor color = m_button->palette().color(QPalette::ButtonText);
            const QToolBar *bar = qobject_cast<QToolBar *>(m_button->parentWidget());
            const bool down = bar && bar->orientation() == Qt::Vertical;
            if (m_icon.isNull() || color != m_color || down != m_down) {
                m_color = color;
                m_down = down;
                m_icon = chevrons();
            }
            if (m_button->icon().cacheKey() != m_icon.cacheKey()) {
                m_button->setIcon(m_icon); // paints once more
            }
        }
        return QObject::eventFilter(object, event);
    }

private:
    QIcon chevrons() const
    {
        QPixmap pixmap(64, 64);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(m_color, 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (m_down) {
            painter.translate(64, 0);
            painter.rotate(90);
        }
        for (const double x : {14.0, 34.0}) {
            painter.drawPolyline(QPolygonF({QPointF(x, 16), QPointF(x + 16, 32), QPointF(x, 48)}));
        }
        painter.end();
        return QIcon(pixmap);
    }

    QToolButton *m_button;
    QIcon m_icon;
    QColor m_color;
    bool m_down = false;
};
}

void Ink::showToolBarArrows(QWidget *window)
{
    const QList<QToolBar *> bars = window->findChildren<QToolBar *>();
    for (QToolBar *bar : bars) {
        QToolButton *button = bar->findChild<QToolButton *>(QStringLiteral("qt_toolbar_ext_button"), Qt::FindDirectChildrenOnly);
        if (button && !button->property("okularinkArrow").toBool()) {
            button->setProperty("okularinkArrow", true);
            new Arrow(button);
        }
    }
}
