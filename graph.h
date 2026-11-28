#pragma once

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVector>
#include <QWheelEvent>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

struct Frame {
    double t = 0, xMin = -8, xMax = 8;
    QVector<double> values;
};

class Graph : public QWidget {
public:
    explicit Graph(const QString& emptyText, QWidget* parent = nullptr)
        : QWidget(parent), emptyText_(emptyText) { setMinimumSize(480, 300); }
    void setFrame(const Frame& frame) { frame_ = frame; hasFrame_ = true; update(); }
    void clear() { hasFrame_ = false; resetZoom(); }
    void setView(double xMin, double xMax, double amplitude) {
        const double bound = std::max(1.5, std::abs(amplitude) * 1.5);
        setBounds(xMin, xMax, -bound, bound);
    }
    void includeValues(const Frame& frame) {
        double bound = viewYMax_;
        for (double y : frame.values)
            if (std::isfinite(y)) bound = std::max(bound, std::abs(y));
        if (bound > viewYMax_) {
            bound = std::min(std::numeric_limits<double>::max(), bound * 1.08);
            viewYMin_ = -bound;
            viewYMax_ = bound;
            update();
        }
    }
    void setBounds(double xMin, double xMax, double yMin, double yMax) {
        viewXMin_ = xMin; viewXMax_ = xMax;
        viewYMin_ = yMin; viewYMax_ = yMax;
        resetZoom();
    }
protected:
    void wheelEvent(QWheelEvent* event) override {
        const double steps = event->angleDelta().y() != 0
            ? event->angleDelta().y() / 120.0 : event->pixelDelta().y() / 70.0;
        if (!hasFrame_ || !plotArea().contains(event->position()) || steps == 0) {
            event->ignore();
            return;
        }
        zoomAt(std::pow(1.25, steps), relativePosition(event->position()));
        event->accept();
    }
    void mousePressEvent(QMouseEvent* event) override {
        if (!hasFrame_ || event->button() != Qt::LeftButton || !plotArea().contains(event->position())) {
            QWidget::mousePressEvent(event);
            return;
        }
        const double x = scaledX(offset_.x() + relativePosition(event->position()).x() / zoom_);
        selectedX_ = x;
        update();
        event->accept();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor("#071b35"));
        const QRectF area = plotArea();
        p.setFont(QFont("Consolas", 9));
        const double xMin = scaledX(offset_.x());
        const double xMax = scaledX(offset_.x() + 1 / zoom_);
        const double yMax = scaledY(offset_.y());
        const double yMin = scaledY(offset_.y() + 1 / zoom_);
        const double halfYMin = yMin / 2;
        const double halfYRange = yMax / 2 - halfYMin;
        auto mapX = [&](double x) { return area.left() + (x - xMin) / (xMax - xMin) * area.width(); };
        auto mapY = [&](double y) {
            const double fraction = (y / 2 - halfYMin) / halfYRange;
            return area.bottom() - std::clamp(fraction, -10.0, 11.0) * area.height();
        };
        p.setPen(QPen(QColor("#25486c"), 1));
        const int xTicks = area.width() >= 640 ? 8 : 4;
        for (int i = 0; i <= xTicks; ++i) {
            const double x = area.left() + i * area.width() / xTicks;
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            const double number = i == xTicks ? xMax : xMin + i * (xMax - xMin) / xTicks;
            p.setPen(QColor("#91aac3"));
            p.drawText(QRectF(x - 50, area.bottom() + 7, 100, 18), Qt::AlignCenter, QString::number(number, 'g', 8));
            p.setPen(QPen(QColor("#25486c"), 1));
        }
        for (int i = 0; i <= 6; ++i) {
            const double y = area.top() + i * area.height() / 6.;
            p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
            p.setPen(QColor("#91aac3"));
            p.drawText(QRectF(2, y - 10, 86, 20), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(yMax * (1.0 - i / 6.0) + yMin * (i / 6.0), 'g', 6));
            p.setPen(QPen(QColor("#25486c"), 1));
        }
        p.setPen(QPen(QColor("#739abd"), 1.4));
        if (yMin <= 0 && yMax >= 0)
            p.drawLine(QPointF(area.left(), mapY(0)), QPointF(area.right(), mapY(0)));
        if (xMin <= 0 && xMax >= 0)
            p.drawLine(QPointF(mapX(0), area.top()), QPointF(mapX(0), area.bottom()));
        p.setPen(QColor("#d6eaff"));
        p.drawText(QRectF(area.right() - 36, area.bottom() + 27, 50, 18), Qt::AlignCenter, "X");
        p.drawText(QRectF(3, 6, 43, 22), Qt::AlignCenter, "Y");
        if (!hasFrame_ || frame_.values.size() < 2) {
            p.setPen(QColor("#7f9fbd"));
            p.drawText(area, Qt::AlignCenter, emptyText_);
            return;
        }
        QPainterPath path;
        const int n = frame_.values.size();
        bool newSegment = true;
        int segmentPoints = 0;
        QPointF previous;
        QVector<QPointF> isolated;
        for (int i = 0; i < n; ++i) {
            const double value = frame_.values.at(i);
            if (!std::isfinite(value)) {
                if (segmentPoints == 1) isolated.append(previous);
                newSegment = true;
                segmentPoints = 0;
                continue;
            }
            const QPointF point(mapX(frame_.xMin + (frame_.xMax - frame_.xMin) * i / (n - 1)), mapY(value));
            if (newSegment) path.moveTo(point); else path.lineTo(point);
            previous = point;
            newSegment = false;
            ++segmentPoints;
        }
        if (segmentPoints == 1) isolated.append(previous);
        p.save();
        p.setClipRect(area);
        p.setPen(QPen(QColor("#27d5ef"), 2.8));
        p.drawPath(path);
        if (!isolated.isEmpty()) p.drawPoints(isolated.constData(), isolated.size());
        p.restore();
        if (selectedX_ && *selectedX_ >= xMin && *selectedX_ <= xMax) {
            const double y = valueAt(*selectedX_);
            const QString text = std::isfinite(y)
                ? QString("X = %1    Y = %2").arg(*selectedX_, 0, 'g', 8).arg(y, 0, 'g', 8)
                : QString("X = %1    Y = —").arg(*selectedX_, 0, 'g', 8);
            const double x = mapX(*selectedX_);
            p.setPen(QPen(QColor("#91aac3"), 1, Qt::DashLine));
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            if (std::isfinite(y) && y >= yMin && y <= yMax) {
                p.setPen(QColor("#c4f8ff"));
                p.setBrush(QColor("#27d5ef"));
                p.drawEllipse(QPointF(x, mapY(y)), 4, 4);
            }
            QRectF box(area.left() + 7, area.top() + 7, p.fontMetrics().horizontalAdvance(text) + 16, 24);
            p.fillRect(box, QColor("#102c51"));
            p.setPen(QColor("#d6eaff"));
            p.drawText(box, Qt::AlignCenter, text);
        }
    }
private:
    void resetZoom() {
        zoom_ = 1.0;
        offset_ = {};
        selectedX_.reset();
        update();
    }
    QRectF plotArea() const { return rect().adjusted(96, 26, -53, -47); }
    QPointF relativePosition(const QPointF& pos) const {
        const auto area = plotArea();
        return {(pos.x() - area.left()) / area.width(), (pos.y() - area.top()) / area.height()};
    }
    double scaledX(double fraction) const {
        return viewXMin_ * (1.0 - fraction) + viewXMax_ * fraction;
    }
    double scaledY(double fraction) const {
        return viewYMax_ * (1.0 - fraction) + viewYMin_ * fraction;
    }
    void zoomAt(double factor, QPointF anchor) {
        if (!hasFrame_) return;
        const double next = std::clamp(zoom_ * factor, 1.0, 64.0);
        const double size = 1 / next;
        const QPointF top = offset_ + (1 / zoom_ - size) * anchor;
        offset_ = {std::clamp(top.x(), 0.0, 1 - size), std::clamp(top.y(), 0.0, 1 - size)};
        zoom_ = next;
        update();
    }
    double valueAt(double x) const {
        if (x < frame_.xMin || x > frame_.xMax) return NAN;
        const int last = frame_.values.size() - 1;
        const double sample = std::clamp((x - frame_.xMin) / (frame_.xMax - frame_.xMin) * last, 0.0,
                                         static_cast<double>(last));
        const int i = static_cast<int>(sample);
        const double left = frame_.values.at(i);
        const double fraction = sample - i;
        if (fraction == 0 || i == last) return left;
        return left * (1 - fraction) + frame_.values.at(i + 1) * fraction;
    }

    QString emptyText_;
    bool hasFrame_ = false;
    Frame frame_;
    double zoom_ = 1;
    QPointF offset_;
    std::optional<double> selectedX_;
    double viewXMin_ = -8.0, viewXMax_ = 8.0, viewYMin_ = -1.5, viewYMax_ = 1.5;
};
