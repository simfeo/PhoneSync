#pragma once

#include <QColor>
#include <QWidget>

class QVariantAnimation;

namespace theme
{
    inline const QColor kAccent{ 0x34, 0xd3, 0x99 };
    inline const QColor kAccentDeep{ 0x05, 0x96, 0x69 };
    inline const QColor kIdle{ 0x5b, 0x67, 0x82 };
    inline const QColor kWarn{ 0xf5, 0x9e, 0x0b };
    inline const QColor kError{ 0xf4, 0x3f, 0x5e };
    inline const QColor kText{ 0xe8, 0xed, 0xf7 };
    inline const QColor kMuted{ 0x8b, 0x97, 0xb3 };
}

// Window background: deep gradient with a soft accent glow.
class Backdrop : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override;
};

// The ActiveSync-style pair of chasing arrows; spins while busy, optional progress ring.
class SyncOrb : public QWidget
{
    Q_OBJECT
public:
    explicit SyncOrb(QWidget* parent = nullptr);

    void setColor(const QColor& color);
    void setSpinning(bool spinning);
    void setProgress(double progress); // < 0 hides the ring
    void setCenterText(const QString& big, const QString& small);

    QSize sizeHint() const override { return { 220, 220 }; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QColor m_color = theme::kIdle;
    double m_angle = 0;
    double m_progress = -1;
    QString m_big, m_small;
    QVariantAnimation* m_spin;
};

class PhoneGlyph : public QWidget
{
public:
    using QWidget::QWidget;
    void setConnected(bool connected);
    QSize sizeHint() const override { return { 64, 112 }; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    bool m_connected = false;
};

class StatusPill : public QWidget
{
public:
    using QWidget::QWidget;
    void setStatus(const QString& text, const QColor& color);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_text;
    QColor m_color = theme::kIdle;
};
