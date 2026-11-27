#include "widgets.h"

#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>
#include <QtMath>

void Backdrop::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient base(0, 0, width(), height());
    base.setColorAt(0, QColor(0x0d, 0x12, 0x1f));
    base.setColorAt(1, QColor(0x12, 0x18, 0x2b));
    p.fillRect(rect(), base);

    QRadialGradient glow(QPointF(width() * 0.5, height() * 0.38), width() * 0.45);
    QColor accent = theme::kAccent;
    accent.setAlpha(34);
    glow.setColorAt(0, accent);
    glow.setColorAt(1, Qt::transparent);
    p.fillRect(rect(), glow);

    QRadialGradient corner(QPointF(width(), 0), width() * 0.5);
    corner.setColorAt(0, QColor(0x63, 0x66, 0xf1, 28));
    corner.setColorAt(1, Qt::transparent);
    p.fillRect(rect(), corner);
}

SyncOrb::SyncOrb(QWidget* parent) : QWidget(parent), m_spin(new QVariantAnimation(this))
{
    m_spin->setStartValue(0.0);
    m_spin->setEndValue(360.0);
    m_spin->setDuration(1400);
    m_spin->setLoopCount(-1);
    connect(m_spin, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_angle = v.toDouble();
        update();
    });
    setMinimumSize(180, 180);
}

void SyncOrb::setColor(const QColor& color)
{
    m_color = color;
    update();
}

void SyncOrb::setSpinning(bool spinning)
{
    if (spinning && m_spin->state() != QAbstractAnimation::Running)
        m_spin->start();
    else if (!spinning && m_spin->state() == QAbstractAnimation::Running)
    {
        m_spin->stop();
        m_angle = 0;
        update();
    }
}

void SyncOrb::setProgress(double progress)
{
    m_progress = progress;
    update();
}

void SyncOrb::setCenterText(const QString& big, const QString& small)
{
    m_big = big;
    m_small = small;
    update();
}

namespace
{
    // Arc of the chasing-arrows mark with an arrowhead at its counter-clockwise end.
    void drawArrowArc(QPainter& p, const QPointF& c, double r, double startDeg, double spanDeg, double width, const QColor& color)
    {
        const QRectF box(c.x() - r, c.y() - r, 2 * r, 2 * r);
        QPainterPath arc;
        arc.arcMoveTo(box, startDeg);
        arc.arcTo(box, startDeg, spanDeg);

        QConicalGradient grad(c, startDeg);
        QColor tail = color;
        tail.setAlpha(40);
        grad.setColorAt(0, tail);
        grad.setColorAt(spanDeg / 360.0, color);
        p.setPen(QPen(QBrush(grad), width, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(arc);

        const double a = qDegreesToRadians(startDeg + spanDeg);
        const QPointF end(c.x() + r * qCos(a), c.y() - r * qSin(a));
        const QPointF tangent(-qSin(a), -qCos(a));
        const QPointF normal(qCos(a), -qSin(a));
        const double h = width * 1.6;
        QPolygonF head;
        head << end + tangent * h * 1.1 << end + normal * h << end - normal * h;
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPolygon(head);
    }
}

void SyncOrb::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double side = qMin(width(), height());
    const QPointF c(width() / 2.0, height() / 2.0);
    const double outer = side / 2.0 - 4;

    QRadialGradient halo(c, outer);
    QColor haloColor = m_color;
    haloColor.setAlpha(60);
    halo.setColorAt(0.55, haloColor);
    halo.setColorAt(1, Qt::transparent);
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(c, outer, outer);

    const double disc = outer * 0.78;
    QLinearGradient discGrad(c.x(), c.y() - disc, c.x(), c.y() + disc);
    discGrad.setColorAt(0, QColor(0x22, 0x2b, 0x42));
    discGrad.setColorAt(1, QColor(0x15, 0x1b, 0x2c));
    p.setBrush(discGrad);
    p.setPen(QPen(QColor(255, 255, 255, 22), 1.2));
    p.drawEllipse(c, disc, disc);

    if (m_progress >= 0)
    {
        const double rr = outer * 0.9;
        const QRectF box(c.x() - rr, c.y() - rr, 2 * rr, 2 * rr);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 18), 4, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(box);
        p.setPen(QPen(m_color, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(box, 90 * 16, -int(qBound(0.0, m_progress, 1.0) * 360 * 16));
    }

    p.save();
    p.translate(c);
    p.rotate(-m_angle);
    p.translate(-c);
    const double r = disc * 0.72;
    const double w = qMax(4.0, side * 0.035);
    drawArrowArc(p, c, r, 20, 140, w, m_color);
    drawArrowArc(p, c, r, 200, 140, w, m_color);
    p.restore();

    if (!m_big.isEmpty())
    {
        QFont big = font();
        big.setPixelSize(int(side * 0.17));
        big.setWeight(QFont::DemiBold);
        p.setFont(big);
        p.setPen(theme::kText);
        const QRectF bigRect(c.x() - r, c.y() - side * 0.13, 2 * r, side * 0.18);
        p.drawText(bigRect, Qt::AlignCenter, m_big);

        QFont small = font();
        small.setPixelSize(int(side * 0.06));
        small.setLetterSpacing(QFont::AbsoluteSpacing, 1.2);
        p.setFont(small);
        p.setPen(theme::kMuted);
        p.drawText(QRectF(c.x() - r, c.y() + side * 0.05, 2 * r, side * 0.08), Qt::AlignCenter, m_small.toUpper());
    }
}

void PhoneGlyph::setConnected(bool connected)
{
    m_connected = connected;
    update();
}

void PhoneGlyph::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double h = qMin(double(height()) - 4, width() * 1.85);
    const double w = h / 1.85;
    const QRectF body((width() - w) / 2, (height() - h) / 2, w, h);

    p.setPen(QPen(QColor(255, 255, 255, 40), 1.5));
    p.setBrush(QColor(0x1a, 0x21, 0x33));
    p.drawRoundedRect(body, w * 0.18, w * 0.18);

    const QRectF screen = body.adjusted(w * 0.07, w * 0.07, -w * 0.07, -w * 0.07);
    QLinearGradient sg(screen.topLeft(), screen.bottomRight());
    if (m_connected)
    {
        sg.setColorAt(0, theme::kAccentDeep);
        sg.setColorAt(1, QColor(0x1e, 0x3a, 0x8a));
    }
    else
    {
        sg.setColorAt(0, QColor(0x26, 0x2e, 0x44));
        sg.setColorAt(1, QColor(0x1b, 0x22, 0x35));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(sg);
    p.drawRoundedRect(screen, w * 0.12, w * 0.12);

    p.setBrush(QColor(0, 0, 0, 160));
    p.drawEllipse(QPointF(screen.center().x(), screen.top() + w * 0.09), w * 0.04, w * 0.04);

    if (m_connected)
    {
        // Small photo glyph: a mountain inside a frame.
        const QRectF pic(screen.center().x() - w * 0.22, screen.center().y() - w * 0.16, w * 0.44, w * 0.32);
        p.setBrush(QColor(255, 255, 255, 50));
        p.drawRoundedRect(pic, 3, 3);
        QPolygonF hill;
        hill << QPointF(pic.left() + 2, pic.bottom() - 2) << QPointF(pic.left() + pic.width() * 0.4, pic.top() + pic.height() * 0.4)
             << QPointF(pic.left() + pic.width() * 0.6, pic.top() + pic.height() * 0.65)
             << QPointF(pic.left() + pic.width() * 0.75, pic.top() + pic.height() * 0.5) << QPointF(pic.right() - 2, pic.bottom() - 2);
        p.setBrush(QColor(255, 255, 255, 150));
        p.drawPolygon(hill);
        p.drawEllipse(QPointF(pic.right() - pic.width() * 0.22, pic.top() + pic.height() * 0.28), 2.2, 2.2);
    }
}

void StatusPill::setStatus(const QString& text, const QColor& color)
{
    m_text = text;
    m_color = color;
    updateGeometry();
    update();
}

QSize StatusPill::sizeHint() const
{
    return { fontMetrics().horizontalAdvance(m_text) + 40, 30 };
}

void StatusPill::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor fill = m_color;
    fill.setAlpha(30);
    QColor border = m_color;
    border.setAlpha(90);
    p.setPen(QPen(border, 1));
    p.setBrush(fill);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);

    QColor glow = m_color;
    glow.setAlpha(80);
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(QPointF(16, r.center().y()), 6, 6);
    p.setBrush(m_color);
    p.drawEllipse(QPointF(16, r.center().y()), 3.5, 3.5);

    p.setPen(theme::kText);
    p.drawText(r.adjusted(28, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, m_text);
}
