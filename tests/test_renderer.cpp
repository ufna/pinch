#include <QtTest>

#include "renderer.h"

#include <QPainter>

namespace {
const QRgb kWhite = qRgb(255, 255, 255);
const QRgb kRed = qRgb(255, 0, 0);

QImage whiteImage(int w, int h)
{
    QImage image(w, h, QImage::Format_RGB32);
    image.fill(kWhite);
    return image;
}

Annotation make(Tool tool, QVector<QPoint> points, int thickness = 4, QColor color = QColor(255, 0, 0))
{
    Annotation a;
    a.tool = tool;
    a.style = Style{color, thickness};
    a.points = std::move(points);
    return a;
}

bool isReddish(QRgb p)
{
    return qRed(p) > 200 && qGreen(p) < 80 && qBlue(p) < 80;
}

// Холст с запасом вокруг координат изображения: рисунок, вышедший за проверяемые границы, не обрезается.
const QPoint kOffset(250, 250);

QImage drawn(const Annotation& a, int counterNumber = 1)
{
    QImage canvas = whiteImage(800, 800);
    QPainter painter(&canvas);
    painter.translate(kOffset);
    drawAnnotation(painter, a, counterNumber);
    return canvas;
}

// Наименьший прямоугольник в координатах изображения, вне которого рисунки совпадают.
QRect differingArea(const QImage& a, const QImage& b)
{
    QRect area;
    for (int y = 0; y < a.height(); ++y) {
        const auto* p = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* q = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        if (std::equal(p, p + a.width(), q))
            continue;
        int left = 0;
        while (p[left] == q[left])
            ++left;
        int right = a.width() - 1;
        while (p[right] == q[right])
            --right;
        area |= QRect(QPoint(left, y), QPoint(right, y));
    }
    return area.translated(-kOffset);
}

QString describe(const Annotation& a)
{
    QString text = QStringLiteral("tool %1, thickness %2:").arg(int(a.tool)).arg(a.style.thickness);
    for (const QPoint& p : a.points)
        text += QStringLiteral(" (%1,%2)").arg(p.x()).arg(p.y());
    return text;
}
}

class TestRenderer : public QObject {
    Q_OBJECT
private slots:
    void cropsToSelection()
    {
        QImage base = whiteImage(100, 100);
        base.setPixel(30, 40, qRgb(1, 2, 3));
        const QImage out = render(base, QRect(20, 30, 50, 50), {});
        QCOMPARE(out.size(), QSize(50, 50));
        QCOMPARE(out.format(), QImage::Format_RGB32);
        QCOMPARE(out.pixel(10, 10), qRgb(1, 2, 3));
    }

    void emptySelectionGivesNullImage()
    {
        QVERIFY(render(whiteImage(10, 10), QRect(), {}).isNull());
    }

    void rectOutlineWithOffset()
    {
        const QImage out = render(whiteImage(200, 200), QRect(50, 50, 100, 100),
                                  {make(Tool::Rect, {{60, 60}, {120, 110}})});
        QCOMPARE(out.pixel(10, 35), kRed);   // левая сторона x=60 → 10 в результате
        QCOMPARE(out.pixel(40, 35), kWhite); // середина не закрашена
    }

    void ellipseOutline()
    {
        const QImage out = render(whiteImage(100, 100), QRect(0, 0, 100, 100),
                                  {make(Tool::Ellipse, {{10, 10}, {90, 90}})});
        QVERIFY(isReddish(out.pixel(10, 50)));
        QCOMPARE(out.pixel(50, 50), kWhite);
    }

    void arrowHasHead()
    {
        const QImage out = render(whiteImage(100, 100), QRect(0, 0, 100, 100),
                                  {make(Tool::Arrow, {{10, 50}, {90, 50}})});
        QVERIFY(isReddish(out.pixel(40, 50))); // древко
        QCOMPARE(out.pixel(40, 56), kWhite);    // древко толщиной 4
        QVERIFY(isReddish(out.pixel(85, 50))); // наконечник
        QVERIFY(isReddish(out.pixel(80, 53))); // наконечник шире древка
    }

    void markerIsTranslucent()
    {
        const QImage out = render(whiteImage(100, 100), QRect(0, 0, 100, 100),
                                  {make(Tool::Marker, {{10, 50}, {90, 50}})});
        const QRgb p = out.pixel(50, 50);
        QVERIFY(qRed(p) >= 250);
        QVERIFY2(qGreen(p) >= 140 && qGreen(p) <= 170, qPrintable(QString::number(qGreen(p))));
    }

    void markerSelfOverlapDoesNotDarken()
    {
        const QImage out = render(whiteImage(100, 100), QRect(0, 0, 100, 100),
                                  {make(Tool::Marker, {{10, 50}, {90, 50}, {50, 10}, {50, 90}})});
        const int crossing = qGreen(out.pixel(50, 50));
        const int single = qGreen(out.pixel(70, 50));
        QVERIFY2(std::abs(crossing - single) <= 3, qPrintable(QStringLiteral("%1 vs %2").arg(crossing).arg(single)));
    }

    void freehandRoundsCorners_data()
    {
        QTest::addColumn<int>("tool");
        QTest::addColumn<int>("tipY");
        QTest::newRow("pen") << int(Tool::Pen) << 16;
        QTest::newRow("marker") << int(Tool::Marker) << 15;
    }

    void freehandRoundsCorners()
    {
        QFETCH(int, tool);
        QFETCH(int, tipY);
        const QImage out = render(whiteImage(64, 64), QRect(0, 0, 64, 64),
                                  {make(Tool(tool), {{16, 32}, {32, 16}, {48, 32}}, 1)});
        QCOMPARE(out.pixel(32, tipY), kWhite); // вершина исходной ломаной скруглена
        QVERIFY(out.pixel(32, 18) != kWhite);
    }

    void pixelateMakesUniformBlocks()
    {
        QImage base(100, 60, QImage::Format_RGB32);
        for (int y = 0; y < base.height(); ++y)
            for (int x = 0; x < base.width(); ++x)
                base.setPixel(x, y, qRgb((x * 37) % 256, (y * 53) % 256, ((x + y) * 11) % 256));
        // thickness 3 → блок max(12, 12) = 12; область 48×24 → ровно 4×2 блока.
        const QImage out = render(base, base.rect(), {make(Tool::Pixelate, {{0, 0}, {47, 23}}, 3)});
        bool changed = false;
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 48; ++x) {
                QCOMPARE(out.pixel(x, y), out.pixel(x / 12 * 12, y / 12 * 12));
                changed = changed || out.pixel(x, y) != base.pixel(x, y);
            }
        }
        QVERIFY(changed);
        QCOMPARE(out.pixel(60, 30), base.pixel(60, 30)); // вне области без изменений
    }

    void pixelateCoversEarlierDrawing()
    {
        const QImage out = render(whiteImage(100, 60), QRect(0, 0, 100, 60),
                                  {make(Tool::Line, {{0, 5}, {47, 5}}, 2, QColor(0, 0, 0)),
                                   make(Tool::Pixelate, {{0, 0}, {47, 23}}, 3)});
        const QRgb p = out.pixel(5, 5);
        QVERIFY(qRed(p) > 0 && qRed(p) < 255); // чёрная линия усреднена с белым фоном
    }

    void textIsDrawn()
    {
        Annotation a = make(Tool::Text, {{10, 10}});
        a.text = QStringLiteral("ЖЖ\nЖ");
        const QImage out = render(whiteImage(120, 120), QRect(0, 0, 120, 120), {a});
        int red = 0;
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x)
                red += isReddish(out.pixel(x, y)) ? 1 : 0;
        QVERIFY2(red > 20, qPrintable(QString::number(red)));
    }

    void counterIsFilledCircle()
    {
        // thickness 4 → диаметр 32, центр (50,50).
        const QImage out = render(whiteImage(100, 100), QRect(0, 0, 100, 100), {make(Tool::Counter, {{50, 50}})});
        QVERIFY(isReddish(out.pixel(38, 50)));
        QCOMPARE(out.pixel(50, 75), kWhite);
    }

    // Всё, что рисует аннотация, лежит в annotationBounds: по ним перерисовывается рисуемая фигура.
    void boundsCoverDrawing()
    {
        const QVector<QVector<QPoint>> boxes = {
            {{50, 50}, {50, 50}}, {{50, 50}, {50, 150}}, {{50, 50}, {150, 50}}, {{50, 50}, {51, 52}},
            {{150, 130}, {50, 50}},
        };
        const QVector<QPoint> zigzag = {{50, 50}, {160, 60}, {55, 64}, {170, 170}, {169, 171}};
        for (const int t : {1, 3, 4, 24, 40}) {
            QVector<Annotation> cases = {
                make(Tool::Pen, {{50, 50}}, t), make(Tool::Pen, zigzag, t), make(Tool::Marker, zigzag, t),
                make(Tool::Line, {{50, 50}, {50, 50}}, t), make(Tool::Line, {{50, 50}, {170, 110}}, t),
                make(Tool::Arrow, {{50, 50}, {51, 50}}, t), make(Tool::Arrow, {{170, 110}, {50, 50}}, t),
                make(Tool::Arrow, {{50, 50}, {50, 170}}, t), make(Tool::Counter, {{50, 50}}, t),
            };
            for (const Tool tool : {Tool::Rect, Tool::Ellipse, Tool::Pixelate}) {
                for (const QVector<QPoint>& box : boxes)
                    cases.append(make(tool, box, t));
            }
            // Знаки над буквой, поставленные один на другой, и арабская вязь выходят за высоту строки.
            for (const QString& text : {QStringLiteral("Ajy\nWg|"), QString(), QStringLiteral("\n\nqЙ"),
                                        QStringLiteral("a\u0301\u0302\u0303\u0304"), QStringLiteral("Й\u0301ё"),
                                        QStringLiteral("\u0415\u0301\u0302x"),
                                        QStringLiteral("\u0627\u062e\u062a\u0628\u0627\u0631")}) {
                cases.append(make(Tool::Text, {{50, 50}}, t));
                cases.last().text = text;
            }
            for (const QVector<QPoint>& box : boxes) { // сама пикселизация — в той же рамке
                QImage base(800, 800, QImage::Format_RGB32);
                for (int y = 0; y < base.height(); ++y)
                    for (int x = 0; x < base.width(); ++x)
                        base.setPixel(x, y, qRgb((x * 37) % 256, (y * 53) % 256, ((x + y) * 11) % 256));
                QImage canvas = base;
                const Annotation a = make(Tool::Pixelate, box, t);
                paintAnnotation(canvas, -kOffset, a, 0);
                const QRect changed = differingArea(base, canvas);
                QVERIFY2(changed.isNull() || annotationBounds(a, 0).contains(changed), qPrintable(describe(a)));
            }
            for (const Annotation& a : std::as_const(cases)) {
                for (const int number : {1, 123456}) {
                    const QRect inked = differingArea(drawn(a, number), whiteImage(800, 800));
                    const QRect bounds = annotationBounds(a, number);
                    QVERIFY2(inked.isNull() || bounds.contains(inked),
                             qPrintable(QStringLiteral("%1 %2 drawn in %3,%4 %5x%6, bounds %7,%8 %9x%10")
                                            .arg(describe(a), a.text).arg(inked.x()).arg(inked.y())
                                            .arg(inked.width()).arg(inked.height()).arg(bounds.x()).arg(bounds.y())
                                            .arg(bounds.width()).arg(bounds.height())));
                }
            }
        }
    }

    // Новая точка карандаша или маркера меняет рисунок только в lastSegmentBounds, в том числе на разворотах,
    // самопересечениях и коротких отрезках.
    void lastSegmentBoundsCoverChange()
    {
        const QVector<QPoint> path = {{100, 100}, {300, 120}, {110, 130}, {250, 300}, {240, 90},
                                      {241, 91},  {120, 280}, {121, 280}, {300, 300}};
        for (const Tool tool : {Tool::Pen, Tool::Marker}) {
            for (const int t : {1, 4, 24, 40}) {
                Annotation a = make(tool, {path.constFirst()}, t);
                QImage before = drawn(a);
                for (int i = 1; i < path.size(); ++i) {
                    a.points.append(path.at(i));
                    const QImage after = drawn(a);
                    const QRect changed = differingArea(before, after);
                    const QRect bounds = lastSegmentBounds(a);
                    QVERIFY2(changed.isNull() || bounds.contains(changed), qPrintable(describe(a)));
                    before = after;
                }
                QVERIFY(!lastSegmentBounds(a).contains(path.constFirst())); // не весь путь
            }
        }
    }

    void sizesFromThickness()
    {
        QCOMPARE(markerWidth(4), 16);
        QCOMPARE(textPixelSize(4), 22);
        QCOMPARE(counterDiameter(4), 32);
        QCOMPARE(pixelateBlock(1), 12);
        QCOMPARE(pixelateBlock(5), 20);
        QCOMPARE(arrowHeadLength(1), 10);
        QCOMPARE(arrowHeadLength(4), 16);
        QCOMPARE(textFont(4).pixelSize(), 22);
    }
};

QTEST_MAIN(TestRenderer)
#include "test_renderer.moc"
