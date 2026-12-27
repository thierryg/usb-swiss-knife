#include "gui/widgets/Widgets.h"

#include "gui/Theme.h"

#include <QMessageBox>
#include <QPainter>
#include <QResizeEvent>

#include <algorithm>

namespace usk {

Card::Card(const QString& title, const QString& description, QWidget* parent)
    : QFrame(parent), m_body(new QVBoxLayout(this))
{
    setObjectName(QStringLiteral("card"));
    m_body->setContentsMargins(16, 14, 16, 14);
    m_body->setSpacing(8);
    if (!title.isEmpty()) {
        auto* label = textLabel(title);
        label->setObjectName(QStringLiteral("cardTitle"));
        m_body->addWidget(label);
    }
    if (!description.isEmpty()) {
        m_body->addWidget(mutedLabel(description));
    }
}

ResponsiveGrid::ResponsiveGrid(int minimumColumnWidth, QWidget* parent)
    : QWidget(parent), m_grid(new QGridLayout(this)), m_minimumColumnWidth(minimumColumnWidth)
{
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(12);
    // The widget must be able to shrink below the width of its current columns.
    m_grid->setSizeConstraint(QLayout::SetNoConstraint);
}

void ResponsiveGrid::addWidget(QWidget* widget)
{
    m_widgets.append(widget);
    arrange(std::max(1, m_columns));
}

QSize ResponsiveGrid::minimumSizeHint() const
{
    return {m_minimumColumnWidth, m_grid->minimumSize().height()};
}

void ResponsiveGrid::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const int count = m_keepColumns ? 6 : std::max(1, static_cast<int>(m_widgets.size()));
    const int columns =
        std::clamp((event->size().width() + m_grid->spacing()) / (m_minimumColumnWidth + m_grid->spacing()), 1, count);
    if (columns != m_columns) {
        arrange(columns);
    }
}

void ResponsiveGrid::arrange(int columns)
{
    m_columns = columns;
    while (auto* item = m_grid->takeAt(0)) {
        delete item; // Only the layout item: the widget is added again below.
    }
    for (int column = 0; column < m_grid->columnCount(); ++column) {
        m_grid->setColumnStretch(column, column < columns ? 1 : 0);
    }
    for (int i = 0; i < m_widgets.size(); ++i) {
        m_grid->addWidget(m_widgets.at(i), i / columns, i % columns);
        m_grid->setColumnStretch(i % columns, 1);
    }
    for (int column = 0; m_keepColumns && column < columns; ++column) {
        m_grid->setColumnStretch(column, 1);
    }
    updateGeometry();
}

FlowLayout::FlowLayout(QWidget* parent, int gap) : QLayout(parent), m_gap(gap) {}

FlowLayout::~FlowLayout()
{
    qDeleteAll(m_items);
}

QLayoutItem* FlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

int FlowLayout::heightForWidth(int width) const
{
    return arrange({0, 0, width, 0}, false);
}

void FlowLayout::setGeometry(const QRect& rect)
{
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const auto* item : m_items) {
        size = size.expandedTo(item->minimumSize());
    }
    const auto margins = contentsMargins();
    return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
}

int FlowLayout::arrange(const QRect& rect, bool apply) const
{
    const auto margins = contentsMargins();
    const QRect area = rect.marginsRemoved(margins);
    int x = area.x();
    int y = area.y();
    int lineHeight = 0;
    for (auto* item : m_items) {
        if (item->isEmpty()) {
            continue; // Hidden widget.
        }
        const QSize size = item->sizeHint();
        if (x > area.x() && x + size.width() > area.right() + 1) {
            x = area.x();
            y += lineHeight + m_gap;
            lineHeight = 0;
        }
        if (apply) {
            item->setGeometry({QPoint(x, y), size});
        }
        x += size.width() + m_gap;
        lineHeight = std::max(lineHeight, size.height());
    }
    return y + lineHeight - rect.y() + margins.bottom();
}

ScrollPage::ScrollPage(const QString& title, const QString& description, QWidget* parent) : QScrollArea(parent)
{
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    content->setObjectName(QStringLiteral("pageContent"));
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(24, 20, 24, 24);
    m_body->setSpacing(12);
    auto* heading = textLabel(title);
    heading->setObjectName(QStringLiteral("pageTitle"));
    m_body->addWidget(heading);
    m_body->addWidget(mutedLabel(description));
    setWidget(content);
}

QLabel* textLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

QLabel* logoLabel(int size, QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setObjectName("logo");
    label->setFixedSize(size, size);
    label->setPixmap(
        QIcon(":/usb-swiss-knife/icons/usb-swiss-knife.svg").pixmap({size, size}, label->devicePixelRatioF()));
    return label;
}

QLabel* linkLabel(const QString& html, QWidget* parent)
{
    auto* label = new QLabel(html, parent);
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    label->setOpenExternalLinks(true);
    return label;
}

QWidget* buttonRow(const QList<QWidget*>& buttons)
{
    auto* row = new QWidget;
    auto* layout = new FlowLayout(row, 8);
    layout->setContentsMargins(0, 0, 0, 0);
    for (auto* button : buttons) {
        layout->addWidget(button);
    }
    return row;
}

QLabel* mutedLabel(const QString& text, QWidget* parent)
{
    auto* label = textLabel(text, parent);
    label->setObjectName(QStringLiteral("muted"));
    return label;
}

QPushButton* primaryButton(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setProperty("primary", true);
    return button;
}

QToolButton* iconButton(const QString& icon, const QString& text, const QString& toolTip, QWidget* parent)
{
    auto* button = new QToolButton(parent);
    button->setIcon(Theme::icon(icon));
    button->setIconSize({18, 18});
    button->setText(text);
    button->setToolTip(toolTip);
    button->setAccessibleName(text.isEmpty() ? toolTip : text);
    button->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    return button;
}

void showError(QWidget* parent, const Error& error)
{
    QMessageBox box(QMessageBox::Warning, "USB Swiss Knife", error.message.localized(), QMessageBox::Ok, parent);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(error.details);
    box.exec();
}

void clearLayout(QLayout* layout)
{
    while (auto* item = layout->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        } else if (auto* child = item->layout()) {
            clearLayout(child);
        }
        delete item;
    }
}

QPixmap tintedIcon(const QString& name, const QColor& color, int size, qreal ratio)
{
    QPixmap pixmap = Theme::icon(name).pixmap(QSize(size, size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(QRect(0, 0, size, size), color);
    return pixmap;
}

Badge::Badge(QWidget* parent) : QWidget(parent), m_icon(new QLabel), m_text(new QLabel)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    m_text->setTextFormat(Qt::PlainText);
    layout->addWidget(m_icon);
    layout->addWidget(m_text);
    layout->addStretch();
}

Badge::Badge(const QString& icon, const QString& text, const QColor& color, QWidget* parent) : Badge(parent)
{
    set(icon, text, color);
}

void Badge::set(const QString& icon, const QString& text, const QColor& color)
{
    m_icon->setPixmap(tintedIcon(icon, color, 16, devicePixelRatioF()));
    m_text->setText(text);
}

} // namespace usk
