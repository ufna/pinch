#include <QtTest>

#include "i18n.h"
#include "overlaycontroller.h"
#include "overlaysession.h"
#include "screenview.h"
#include "toolbar.h"

#include <QBackingStore>
#include <QLocale>
#include <QPainter>
#include <QPaintEvent>
#include <QToolButton>
#include <QWindow>

#include <cmath>

namespace {
// Два «монитора»: 400×300 и 400×200 справа; зона (400..799, 200..299) — мёртвая (окна там нет).
// Левая половина снимка серая 100, правая — 150: по пикселю окна видно, какую часть кадра оно рисует.
Capture makeCapture()
{
    Capture c;
    c.image = QImage(800, 300, QImage::Format_RGB32);
    c.image.fill(QColor(100, 100, 100));
    {
        QPainter painter(&c.image);
        painter.fillRect(QRect(400, 0, 400, 300), QColor(150, 150, 150));
    }
    c.origin = QPoint(0, 0);
    c.screens = {QRect(0, 0, 400, 300), QRect(400, 0, 400, 200)};
    return c;
}

// Те же мониторы, но снимок пёстрый: на нём видна любая полоса, оставшаяся от прошлого кадра.
Capture noisyCapture()
{
    Capture c = makeCapture();
    for (int y = 0; y < c.image.height(); ++y)
        for (int x = 0; x < c.image.width(); ++x)
            c.image.setPixel(x, y, qRgb((x * 37) % 256, (y * 53) % 256, ((x + y) * 11) % 256));
    return c;
}

struct Env {
    QTemporaryDir dir;
    OverlayController ctl;
    OverlaySession session{&ctl};
    bool finished = false;
    int finishCount = 0; // finished должен приходить ровно один раз
    QImage copied;
    bool wasCopied = false;
    ScreenView* grabber = nullptr; // окно, получившее нажатие: ему идут движения и отпускание до отпускания кнопки

    explicit Env(Capture capture = makeCapture())
        : ctl(std::move(capture), Settings{}, dir.path())
    {
        QObject::connect(&ctl, &OverlayController::finished, [this] {
            finished = true;
            ++finishCount;
        });
        QObject::connect(&ctl, &OverlayController::copyRequested, [this](const QImage& image) {
            copied = image;
            wasCopied = true;
        });
        session.show();
    }

    ScreenView* view(int i = 0) const { return session.views().at(i); }

    ScreenView* viewAt(QPoint pos) const
    {
        for (ScreenView* v : session.views()) {
            if (v->imageRect().contains(pos))
                return v;
        }
        return nullptr;
    }

    bool allVisible() const
    {
        for (ScreenView* v : session.views()) {
            if (!v->isVisible())
                return false;
        }
        return true;
    }

    bool allHidden() const
    {
        for (ScreenView* v : session.views()) {
            if (v->isVisible())
                return false;
        }
        return true;
    }
};

void sendMouse(QWidget* w, QEvent::Type type, QPoint local, Qt::MouseButton button, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QMouseEvent e(type, QPointF(local), w->mapToGlobal(QPointF(local)), button, buttons, mods);
    QApplication::sendEvent(w, &e);
}

// Событие мыши в координатах изображения. Пока кнопка зажата (от нажатия до отпускания), события получает окно
// нажатия (неявный захват указателя) в своих локальных координатах, даже за своими пределами; иначе — окно под точкой.
void mouse(Env& e, QEvent::Type type, QPoint pos, Qt::MouseButton button, Qt::MouseButtons buttons,
           Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    const bool held = type == QEvent::MouseButtonRelease || (type == QEvent::MouseMove && buttons != Qt::NoButton);
    ScreenView* view = held && e.grabber ? e.grabber : e.viewAt(pos);
    QVERIFY2(view, "no view under the point");
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick)
        e.grabber = view;
    else if (type == QEvent::MouseButtonRelease)
        e.grabber = nullptr;
    sendMouse(view, type, pos - view->imageRect().topLeft(), button, buttons, mods);
}

void drag(Env& e, QPoint from, QPoint to, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    mouse(e, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, mods);
    mouse(e, QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton, mods);
    mouse(e, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, mods);
    mouse(e, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, mods);
}

void click(Env& e, QPoint pos)
{
    mouse(e, QEvent::MouseButtonPress, pos, Qt::LeftButton, Qt::LeftButton);
    mouse(e, QEvent::MouseButtonRelease, pos, Qt::LeftButton, Qt::NoButton);
}

// Клик по виджету (панели) в его локальных координатах.
void clickWidget(QWidget* w, QPoint local)
{
    sendMouse(w, QEvent::MouseButtonPress, local, Qt::LeftButton, Qt::LeftButton);
    sendMouse(w, QEvent::MouseButtonRelease, local, Qt::LeftButton, Qt::NoButton);
}

void wheel(QWidget* w, QPointF local, int dy)
{
    QWheelEvent ev(local, w->mapToGlobal(local), QPoint(), QPoint(0, dy), Qt::NoButton, Qt::NoModifier,
                   Qt::NoScrollPhase, false);
    QApplication::sendEvent(w, &ev);
}

// Нажатие клавиши так, как его присылает X11 в кириллической раскладке.
void rawKey(QWidget* w, int key, Qt::KeyboardModifiers mods, quint32 scanCode, const QString& text)
{
    QKeyEvent e(QEvent::KeyPress, key, mods, scanCode, 0, 0, text);
    QApplication::sendEvent(w, &e);
}

// Платформа offscreen не умеет поднимать окна и захватывать клавиатуру, а сессия делает это при показе (как на X11):
// эти предупреждения платформы — шум. Остальные сообщения идут дальше, в обработчик QTest.
QtMessageHandler g_previousHandler = nullptr;
void filterPlatformNoise(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    if (message == QLatin1String("This plugin does not support raise()")
        || message == QLatin1String("This plugin does not support grabbing the keyboard"))
        return;
    g_previousHandler(type, context, message);
}

// Цвет фона вне выделения: снимок под тем же затемнением, что и в контроллере.
QRgb dimmed(QRgb rgb)
{
    QImage image(1, 1, QImage::Format_RGB32);
    image.fill(rgb);
    QPainter painter(&image);
    painter.fillRect(image.rect(), QColor(0, 0, 0, 120));
    painter.end();
    return image.pixel(0, 0);
}

// Что окно показывает: его буфер (на offscreen — QImage в пикселях устройства, с масштабом QT_SCALE_FACTOR).
QImage shown(ScreenView* view)
{
    return static_cast<QImage*>(view->backingStore()->paintDevice())->copy();
}

// Целый масштаб окна (QT_SCALE_FACTOR 1 или 2): только при нём контроллер перерисовывает окно по частям.
bool integerScale(ScreenView* view)
{
    const qreal dpr = view->windowHandle()->devicePixelRatio();
    return std::abs(dpr - std::round(dpr)) < 1e-4;
}

// Перерисовано по частям, но не дальше нужного (far — точки окна вдали от изменений) — при целом масштабе;
// при дробном окно перерисовано целиком или не тронуто.
void verifyRepaintedNear(const QRegion& dirty, ScreenView* view, const QVector<QPoint>& far)
{
    if (!integerScale(view)) {
        QVERIFY(dirty.isEmpty() || dirty == QRegion(view->rect()));
        return;
    }
    for (const QPoint& p : far)
        QVERIFY2(!dirty.contains(p), qPrintable(QStringLiteral("%1,%2 repainted").arg(p.x()).arg(p.y())));
}

// Окна показывают то же, что после полной перерисовки: частичные перерисовки не оставили ни полос, ни следов.
// Допуск — шум сглаживания: отрезки с плоскими концами Qt обрезает по обрезке рисования и сглаживает чуть иначе.
void verifyShownAsFull(Env& e)
{
    constexpr int kNoise = 4;
    QApplication::processEvents();
    for (ScreenView* view : e.session.views()) {
        const QImage partial = shown(view);
        view->repaint();
        const QImage full = shown(view);
        QCOMPARE(partial.size(), full.size());
        // При дробном масштабе по частям окно перерисовывает только сама Qt — под панелью, когда та появляется или
        // перерисовывает свои кнопки. Её округление там расходится с полной перерисовкой и без частичных перерисовок
        // контроллера (Qt 6.11: панель, появившаяся при отпускании кнопки мыши), поэтому область панели тогда
        // не сравнивается.
        QRect skipped;
        const Toolbar* toolbar = e.ctl.toolbar();
        if (!integerScale(view) && toolbar->isVisible() && toolbar->parentWidget() == view) {
            const qreal dpr = full.devicePixelRatio();
            skipped = QRectF(QPointF(toolbar->pos()) * dpr, QSizeF(toolbar->size()) * dpr)
                          .toAlignedRect()
                          .adjusted(-2, -2, 2, 2);
        }
        QRect differs;
        int worst = 0;
        for (int y = 0; y < full.height(); ++y) {
            const auto* p = reinterpret_cast<const QRgb*>(partial.constScanLine(y));
            const auto* q = reinterpret_cast<const QRgb*>(full.constScanLine(y));
            for (int x = 0; x < full.width(); ++x) {
                const int d = std::max({std::abs(qRed(p[x]) - qRed(q[x])), std::abs(qGreen(p[x]) - qGreen(q[x])),
                                        std::abs(qBlue(p[x]) - qBlue(q[x]))});
                if (skipped.contains(x, y))
                    continue;
                worst = std::max(worst, d);
                if (d > kNoise)
                    differs |= QRect(x, y, 1, 1);
            }
        }
        QVERIFY2(differs.isNull(), qPrintable(QStringLiteral("view at %1,%2, dpr %3: off by up to %4 in %5,%6 %7x%8")
                                                  .arg(view->imageRect().x()).arg(view->imageRect().y())
                                                  .arg(full.devicePixelRatio()).arg(worst).arg(differs.x())
                                                  .arg(differs.y()).arg(differs.width()).arg(differs.height())));
    }
}

// Проверка из теста: при расхождении тест дальше не идёт.
#define VERIFY_SHOWN_AS_FULL(e)                                                                                        \
    do {                                                                                                               \
        verifyShownAsFull(e);                                                                                          \
        if (QTest::currentTestFailed())                                                                                \
            return;                                                                                                    \
    } while (false)

// Копит область, которую окно перерисовывает (в координатах окна).
struct RepaintRecorder : QObject {
    QRegion dirty;

    explicit RepaintRecorder(ScreenView* view)
    {
        QApplication::processEvents(); // отложенные перерисовки — до записи
        view->installEventFilter(this);
    }

    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint)
            dirty += static_cast<QPaintEvent*>(event)->region();
        return false;
    }
};
}

class TestOverlay : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        g_previousHandler = qInstallMessageHandler(filterPlatformNoise);
        // Без таблиц qtTrId вернул бы голый ключ, и .arg() в подсказках панели предупреждал бы о лишних аргументах.
        installTranslations(*QCoreApplication::instance(), QLocale(QStringLiteral("en_US")));
    }
    void cleanupTestCase() { qInstallMessageHandler(g_previousHandler); }

    void dragSelects()
    {
        Env e;
        QVERIFY(!e.ctl.toolbar()->isVisible());
        drag(e, {10, 10}, {110, 60});
        QCOMPARE(e.ctl.selection(), QRect(10, 10, 101, 51));
        QVERIFY(e.ctl.toolbar()->isVisible());
        QCOMPARE(e.ctl.tool(), Tool::None);
        QVERIFY(e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("tool-move"))->isChecked());
    }

    void selectionRepaintsOnlyChangedStrips()
    {
        Env e(noisyCapture());
        RepaintRecorder recorder(e.view());
        mouse(e, QEvent::MouseButtonPress, {20, 40}, Qt::LeftButton, Qt::LeftButton);
        mouse(e, QEvent::MouseMove, {350, 260}, Qt::NoButton, Qt::LeftButton);
        VERIFY_SHOWN_AS_FULL(e);
        for (const QPoint end : {QPoint(355, 265), QPoint(340, 250)}) {
            recorder.dirty = {};
            mouse(e, QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
            QApplication::processEvents();
            QVERIFY(!recorder.dirty.isEmpty());
            verifyRepaintedNear(recorder.dirty, e.view(), {QPoint(180, 150)});
            VERIFY_SHOWN_AS_FULL(e);
        }
    }

    void selectionDragLeavesNoTrace_data()
    {
        QTest::addColumn<bool>("pixelated");
        QTest::newRow("plain") << false;
        // Пикселизация делит на блоки часть фигуры внутри выделения, считая от её угла.
        QTest::newRow("over-pixelate") << true;
    }

    // Выделение тянется в разные стороны и через оба окна: кадр всякий раз — как после полной перерисовки.
    void selectionDragLeavesNoTrace()
    {
        QFETCH(bool, pixelated);
        Env e(noisyCapture());
        QPoint press(20, 15);
        QVector<QPoint> moves;
        for (int i = 0; i < 40; ++i)
            moves.append(QPoint(60 + i * 17, 40 + (i * 13) % 150));
        if (pixelated) {
            drag(e, {10, 10}, {390, 290});
            QTest::keyClick(e.view(), Qt::Key_B);
            drag(e, {50, 50}, {300, 250});
            QTest::keyClick(e.view(), Qt::Key_V); // без инструмента нажатие вне выделения начинает новое
            press = QPoint(600, 190);
            moves.clear();
            for (int i = 0; i < 12; ++i)
                moves.append(QPoint(200 - i * 13, 150 - i * 9));
        }
        mouse(e, QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::LeftButton);
        VERIFY_SHOWN_AS_FULL(e);
        for (const QPoint pos : std::as_const(moves)) {
            mouse(e, QEvent::MouseMove, pos, Qt::NoButton, Qt::LeftButton);
            VERIFY_SHOWN_AS_FULL(e);
        }
        mouse(e, QEvent::MouseButtonRelease, moves.constLast(), Qt::LeftButton, Qt::NoButton);
        VERIFY_SHOWN_AS_FULL(e);
    }

    void drawingRepaintsOnlyAroundStroke_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("thickness");
        QTest::addColumn<bool>("shift");
        QTest::newRow("pen") << int(Qt::Key_P) << 24 << false;
        QTest::newRow("pen-5") << int(Qt::Key_P) << 5 << false;
        QTest::newRow("pen-thin") << int(Qt::Key_P) << 1 << false;
        QTest::newRow("marker") << int(Qt::Key_M) << 24 << false;
        QTest::newRow("marker-thin") << int(Qt::Key_M) << 1 << false;
        QTest::newRow("line") << int(Qt::Key_L) << 24 << false;
        QTest::newRow("line-thin") << int(Qt::Key_L) << 1 << false;
        QTest::newRow("line-shift") << int(Qt::Key_L) << 24 << true;
        QTest::newRow("arrow") << int(Qt::Key_A) << 24 << false;
        QTest::newRow("arrow-5") << int(Qt::Key_A) << 5 << false;
        QTest::newRow("arrow-shift") << int(Qt::Key_A) << 24 << true;
        QTest::newRow("rect") << int(Qt::Key_R) << 24 << false;
        QTest::newRow("rect-thin") << int(Qt::Key_R) << 1 << false;
        QTest::newRow("rect-shift") << int(Qt::Key_R) << 24 << true;
        QTest::newRow("ellipse") << int(Qt::Key_E) << 24 << false;
        QTest::newRow("ellipse-thin") << int(Qt::Key_E) << 1 << false;
        QTest::newRow("ellipse-shift") << int(Qt::Key_E) << 24 << true;
        QTest::newRow("pixelate") << int(Qt::Key_B) << 24 << false;
        QTest::newRow("pixelate-shift") << int(Qt::Key_B) << 24 << true;
    }

    // При рисовании перерисовывается только окрестность фигуры (у карандаша и маркера — последних отрезков),
    // а окна показывают то же, что после полной перерисовки, в том числе после фиксации, Ctrl+Z и Ctrl+Shift+Z.
    void drawingRepaintsOnlyAroundStroke()
    {
        QFETCH(int, key);
        QFETCH(int, thickness);
        QFETCH(bool, shift);
        const Qt::KeyboardModifiers mods = shift ? Qt::ShiftModifier : Qt::NoModifier;
        const bool path = key == Qt::Key_P || key == Qt::Key_M;
        Env e(noisyCapture());
        drag(e, {10, 10}, {790, 190}); // выделение на оба окна
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {40, 30}, {250, 170}); // аннотация под штрихом: кадр рисуется из кэша
        QTest::keyClick(e.view(), Qt::Key(key));
        wheel(e.view(), {50, 50}, (thickness - e.ctl.style().thickness) * 120);
        QCOMPARE(e.ctl.style().thickness, thickness);
        VERIFY_SHOWN_AS_FULL(e);
        RepaintRecorder left(e.view(0));
        RepaintRecorder right(e.view(1));

        const QPoint start(60, 60);
        mouse(e, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton, mods);
        VERIFY_SHOWN_AS_FULL(e);
        // Зигзаг с самопересечением, заходом во второе окно и возвратом к началу; по два движения на кадр.
        const QVector<QPoint> moves = {{120, 70}, {200, 100}, {260, 150}, {330, 120}, {300, 60},
                                       {230, 90}, {420, 150}, {450, 100}, {80, 70}};
        QPoint previous = start;
        for (int i = 0; i < moves.size(); ++i) {
            left.dirty = {};
            right.dirty = {};
            mouse(e, QEvent::MouseMove, (previous + moves.at(i)) / 2 + QPoint(1, 0), Qt::NoButton, Qt::LeftButton,
                  mods);
            mouse(e, QEvent::MouseMove, moves.at(i), Qt::NoButton, Qt::LeftButton, mods);
            previous = moves.at(i);
            QApplication::processEvents();
            QVERIFY(!left.dirty.isEmpty() || !right.dirty.isEmpty());
            // Вне выделения и вдали от фигуры ничего не перерисовывается. Путь только удлиняется: начало штриха
            // далеко от последних отрезков и тоже не перерисовывается.
            QVector<QPoint> far = {QPoint(200, 260)};
            if (path && i >= 2 && i < moves.size() - 1)
                far.append(start);
            verifyRepaintedNear(left.dirty, e.view(0), far);
            verifyRepaintedNear(right.dirty, e.view(1), {QPoint(700, 190) - e.view(1)->imageRect().topLeft()});
            VERIFY_SHOWN_AS_FULL(e);
        }
        mouse(e, QEvent::MouseButtonRelease, moves.constLast(), Qt::LeftButton, Qt::NoButton, mods);
        VERIFY_SHOWN_AS_FULL(e);
        QCOMPARE(e.ctl.document().annotations().size(), 2);
        QTest::keyClick(e.view(), Qt::Key_Z, Qt::ControlModifier);
        VERIFY_SHOWN_AS_FULL(e);
        QTest::keyClick(e.view(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        VERIFY_SHOWN_AS_FULL(e);
    }

    // Эллипс сплющивается и снова раздувается: от прежнего контура не остаётся полос (при дробном масштабе
    // их оставляли края перерисовываемых прямоугольников на полупикселях устройства).
    void reshapedEllipseLeavesNoTrace()
    {
        Env e(noisyCapture());
        drag(e, {10, 10}, {790, 190});
        QTest::keyClick(e.view(), Qt::Key_E);
        QTest::keyClick(e.view(), Qt::Key_4); // 14
        mouse(e, QEvent::MouseButtonPress, {200, 30}, Qt::LeftButton, Qt::LeftButton);
        VERIFY_SHOWN_AS_FULL(e);
        const QPoint moves[] = {{202, 80}, {250, 32}, {201, 31}, {203, 150}, {330, 33}};
        for (const QPoint pos : moves) {
            mouse(e, QEvent::MouseMove, pos, Qt::NoButton, Qt::LeftButton);
            VERIFY_SHOWN_AS_FULL(e);
        }
        mouse(e, QEvent::MouseButtonRelease, {330, 33}, Qt::LeftButton, Qt::NoButton);
        VERIFY_SHOWN_AS_FULL(e);
    }

    void cancelledShapeIsErased_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("thickness");
        QTest::newRow("line") << int(Qt::Key_L) << 24;
        QTest::newRow("arrow") << int(Qt::Key_A) << 24;
        QTest::newRow("rect") << int(Qt::Key_R) << 24;
        QTest::newRow("rect-thin") << int(Qt::Key_R) << 1;
        QTest::newRow("ellipse") << int(Qt::Key_E) << 24;
        QTest::newRow("pixelate") << int(Qt::Key_B) << 24;
    }

    // Фигура, сжатая обратно в точку, отбрасывается при отпускании и не оставляет следов.
    void cancelledShapeIsErased()
    {
        QFETCH(int, key);
        QFETCH(int, thickness);
        Env e(noisyCapture());
        drag(e, {10, 10}, {790, 190});
        QTest::keyClick(e.view(), Qt::Key(key));
        wheel(e.view(), {50, 50}, (thickness - e.ctl.style().thickness) * 120);
        VERIFY_SHOWN_AS_FULL(e);
        for (const QPoint pos : {QPoint(300, 150), QPoint(150, 150)}) {
            mouse(e, QEvent::MouseButtonPress, pos, Qt::LeftButton, Qt::LeftButton);
            mouse(e, QEvent::MouseMove, {450, 40}, Qt::NoButton, Qt::LeftButton);
            VERIFY_SHOWN_AS_FULL(e);
            mouse(e, QEvent::MouseMove, pos, Qt::NoButton, Qt::LeftButton);
            VERIFY_SHOWN_AS_FULL(e);
            mouse(e, QEvent::MouseButtonRelease, pos, Qt::LeftButton, Qt::NoButton);
            QVERIFY(e.ctl.document().annotations().isEmpty());
            VERIFY_SHOWN_AS_FULL(e);
        }
    }

    // Набор текста перерисовывает только старый и новый текст с курсором, а окна показывают то же,
    // что после полной перерисовки.
    void textEditingRepaintsOnlyAroundText()
    {
        Env e(noisyCapture());
        drag(e, {10, 10}, {790, 190});
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {40, 30}, {250, 170});
        QTest::keyClick(e.view(), Qt::Key_T);
        QTest::keyClick(e.view(), Qt::Key_3); // 8: шрифт 34 px
        VERIFY_SHOWN_AS_FULL(e);
        RepaintRecorder left(e.view(0));
        RepaintRecorder right(e.view(1));
        const auto step = [&](const auto& action) {
            if (QTest::currentTestFailed())
                return;
            left.dirty = {};
            right.dirty = {};
            action();
            QApplication::processEvents();
            QVERIFY(!left.dirty.isEmpty());
            verifyRepaintedNear(left.dirty, e.view(0), {QPoint(350, 170)}); // далеко от текста
            // Во втором окне перерисовывается разве что панель (её кнопки толщины и цвета), но не кадр вдали.
            verifyRepaintedNear(right.dirty, e.view(1), {QPoint(700, 190) - e.view(1)->imageRect().topLeft()});
            verifyShownAsFull(e);
        };

        step([&] { click(e, {60, 40}); });
        QVERIFY(e.ctl.isEditingText());
        for (const QChar c : QStringLiteral("Ab\njy")) {
            step([&] {
                if (c == QLatin1Char('\n'))
                    QTest::keyClick(e.view(), Qt::Key_Return);
                else
                    QTest::keyClicks(e.view(), QString(c));
            });
        }
        for (int i = 0; i < 3; ++i) // последняя забойка убирает перевод строки
            step([&] { QTest::keyClick(e.view(), Qt::Key_Backspace); });
        step([&] { wheel(e.view(), {50, 50}, 120); }); // толщина меняет размер вводимого текста
        step([&] { e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("color-1"))->click(); });
        step([&] { QTest::keyClicks(e.view(), QStringLiteral("W")); });
        if (QTest::currentTestFailed())
            return;
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().size(), 2);
        VERIFY_SHOWN_AS_FULL(e);
    }

    // Знаки над буквой выходят за высоту строки, но перерисовываются вместе с ней, пока текст набирается.
    void combiningMarksShownWhileTyping()
    {
        Env e(noisyCapture());
        drag(e, {10, 10}, {790, 190});
        QTest::keyClick(e.view(), Qt::Key_T);
        QTest::keyClick(e.view(), Qt::Key_5); // 24: шрифт 82 px
        click(e, {60, 80});
        VERIFY_SHOWN_AS_FULL(e);
        for (const QString& text : {QStringLiteral("\u0415"), QStringLiteral("\u0301"), QStringLiteral("\u0302"),
                                    QStringLiteral("x")}) {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, text);
            QApplication::sendEvent(e.view(), &press);
            VERIFY_SHOWN_AS_FULL(e);
        }
        wheel(e.view(), {50, 50}, -120 * 16); // текст уменьшается: прежние знаки стираются
        VERIFY_SHOWN_AS_FULL(e);
        QTest::keyClick(e.view(), Qt::Key_Backspace);
        VERIFY_SHOWN_AS_FULL(e);
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("\u0415\u0301\u0302"));
    }

    void clickSelectsScreen()
    {
        Env e;
        click(e, {500, 100});
        QCOMPARE(e.ctl.selection(), QRect(400, 0, 400, 200));
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void noViewCoversDeadZone()
    {
        Env e;
        QCOMPARE(e.session.views().size(), 2);
        QVERIFY(!e.viewAt({500, 250}));
    }

    void dragBeyondEdgeClamps()
    {
        Env e;
        QCOMPARE(e.viewAt({700, 150}), e.view(1));
        drag(e, {700, 150}, {900, 400});
        QCOMPARE(e.ctl.selection(), QRect(700, 150, 100, 150));
    }

    void selectionAcrossViews()
    {
        Env e;
        QCOMPARE(e.viewAt({350, 100}), e.view(0));
        drag(e, {350, 100}, {450, 150}); // все события — первому окну, конец — за его правым краем
        QCOMPARE(e.ctl.selection(), QRect(350, 100, 101, 51));
    }

    void toolbarMovesToOtherView()
    {
        Env e;
        click(e, {500, 100});
        QCOMPARE(e.ctl.selection(), QRect(400, 0, 400, 200));
        QCOMPARE(e.ctl.toolbar()->parentWidget(), e.view(1));
        QVERIFY(e.ctl.toolbar()->isVisible());
        drag(e, {10, 10}, {300, 250}); // новое выделение на первом мониторе
        QCOMPARE(e.ctl.selection(), QRect(10, 10, 291, 241));
        QCOMPARE(e.ctl.toolbar()->parentWidget(), e.view(0));
        QVERIFY(e.ctl.toolbar()->isVisible());
    }

    void keysFromSecondView()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        QTest::keyClick(e.view(1), Qt::Key_P);
        QCOMPARE(e.ctl.tool(), Tool::Pen);
        QTest::keyClick(e.view(1), Qt::Key_V);
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void copyEmittedBeforeHide()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        bool visibleAtCopy = false;
        QObject::connect(&e.ctl, &OverlayController::copyRequested, [&] { visibleAtCopy = e.allVisible(); });
        QTest::keyClick(e.view(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(e.wasCopied);
        QVERIFY(visibleAtCopy);
        QVERIFY(e.allHidden());
    }

    void closingViewCancels_data()
    {
        QTest::addColumn<int>("index");
        QTest::newRow("first") << 0;
        QTest::newRow("second") << 1;
    }

    // Композитор закрыл одно окно (Alt+F4, Super+Q): отменяется весь оверлей, а не прячется одно окно.
    void closingViewCancels()
    {
        QFETCH(int, index);
        Env e;
        drag(e, {10, 10}, {110, 60});
        e.view(index)->close();
        QVERIFY(e.finished);
        QCOMPARE(e.finishCount, 1); // своё скрытие окон (hide) не присылает closeEvent и не отменяет повторно
        QVERIFY(e.allHidden());
        QVERIFY(!e.wasCopied);
    }

    void mirroredScreensShareOneView()
    {
        Capture c;
        c.image = QImage(400, 300, QImage::Format_RGB32);
        c.image.fill(QColor(100, 100, 100));
        c.screens = {QRect(0, 0, 400, 300), QRect(0, 0, 400, 300)}; // два монитора в режиме зеркала
        OverlayController ctl{c, Settings{}, QString()};
        OverlaySession session{&ctl};
        QCOMPARE(session.views().size(), 1);
        QCOMPARE(session.views().at(0)->imageRect(), QRect(0, 0, 400, 300));
    }

    void viewPaintsItsRegion()
    {
        Env e;
        QCOMPARE(e.view(1)->grab().toImage().pixel(10, 10), dimmed(qRgb(150, 150, 150)));
        QCOMPARE(e.view(0)->grab().toImage().pixel(10, 10), dimmed(qRgb(100, 100, 100)));
    }

    void ctrlASelectsAll()
    {
        Env e;
        QTest::keyClick(e.view(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(e.ctl.selection(), QRect(0, 0, 800, 300));
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void moveSelectionByDefault()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        drag(e, {50, 30}, {70, 40});
        QCOMPARE(e.ctl.selection(), QRect(30, 20, 101, 51));
        QVERIFY(e.ctl.document().annotations().isEmpty());
    }

    void resizeByCorner()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        drag(e, {110, 60}, {150, 80});
        QCOMPARE(e.ctl.selection(), QRect(10, 10, 141, 71));
    }

    void dragOutsideStartsNewSelection()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        drag(e, {200, 100}, {300, 200});
        QCOMPARE(e.ctl.selection(), QRect(200, 100, 101, 101));
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void toolKeys()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        const QList<QPair<Qt::Key, Tool>> keys = {
            {Qt::Key_P, Tool::Pen}, {Qt::Key_M, Tool::Marker}, {Qt::Key_L, Tool::Line},
            {Qt::Key_A, Tool::Arrow}, {Qt::Key_R, Tool::Rect}, {Qt::Key_E, Tool::Ellipse},
            {Qt::Key_T, Tool::Text}, {Qt::Key_N, Tool::Counter}, {Qt::Key_B, Tool::Pixelate},
            {Qt::Key_V, Tool::None},
        };
        for (const auto& [key, tool] : keys) {
            QTest::keyClick(e.view(), key);
            QCOMPARE(e.ctl.tool(), tool);
        }
    }

    void toolKeysIgnoredWithoutSelection()
    {
        Env e;
        QTest::keyClick(e.view(), Qt::Key_P);
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void toolbarButtonChangesTool()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("tool-rect"))->click();
        QCOMPARE(e.ctl.tool(), Tool::Rect);
        e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("tool-move"))->click();
        QCOMPARE(e.ctl.tool(), Tool::None);
    }

    void captureSettingsKeepSelectionAndUpdateSaveLocation()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        const QRect selection = e.ctl.selection();
        const QImage result = e.ctl.result();
        QSignalSpy settingsRequested(&e.ctl, &OverlayController::settingsRequested);
        e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("settings"))->click();
        QCOMPARE(settingsRequested.size(), 1);
        QVERIFY(!e.finished);

        const Settings previous;
        Settings updated = previous;
        updated.saveDirectory = e.dir.filePath(QStringLiteral("screenshots"));
        updated.filenameTemplate = QStringLiteral("Shot_<###>");
        updated.showTrayIcon = false;
        e.ctl.applySettings(previous, updated);
        QCOMPARE(e.ctl.selection(), selection);
        QCOMPARE(e.ctl.result(), result);

        QSignalSpy saved(&e.ctl, &OverlayController::saved);
        QTest::keyClick(e.view(), Qt::Key_S, Qt::ControlModifier);
        QCOMPARE(saved.size(), 1);
        const QString path = saved.constFirst().constFirst().toString();
        QCOMPARE(QFileInfo(path).absolutePath(), updated.saveDirectory);
        QCOMPARE(QFileInfo(path).fileName(), QStringLiteral("Shot_001.png"));
    }

    void cyrillicLayoutHotkeys()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        QCOMPARE(e.ctl.tool(), Tool::None);
        rawKey(e.view(), 0x0417, Qt::NoModifier, 33, QStringLiteral("з"));
        QCOMPARE(e.ctl.tool(), Tool::Pen);
        rawKey(e.view(), 0x0421, Qt::ControlModifier, 54, QString());
        QVERIFY(e.wasCopied);
    }

    void ctrlCCopiesSelection()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        QTest::keyClick(e.view(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(e.wasCopied);
        QCOMPARE(e.copied.size(), QSize(101, 51));
        QCOMPARE(e.copied.pixel(5, 5), qRgb(100, 100, 100));
        QVERIFY(e.allHidden());
        QVERIFY(!e.finished);
    }

    void enterSavesAndCopies()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        QSignalSpy saved(&e.ctl, &OverlayController::saved);
        QTest::keyClick(e.view(), Qt::Key_Return);
        QVERIFY(e.wasCopied);
        QCOMPARE(saved.size(), 1);
        const QString path = saved.constFirst().constFirst().toString();
        QCOMPARE(QFileInfo(path).absolutePath(), e.dir.path());
        QCOMPARE(QImage(path).convertToFormat(e.copied.format()), e.copied);
        QVERIFY(e.allHidden());
    }

    void outputIgnoredWithoutSelection()
    {
        Env e;
        QTest::keyClick(e.view(), Qt::Key_C, Qt::ControlModifier);
        QTest::keyClick(e.view(), Qt::Key_S, Qt::ControlModifier);
        QTest::keyClick(e.view(), Qt::Key_Return);
        QVERIFY(!e.wasCopied);
        QVERIFY(!e.finished);
        QVERIFY(e.allVisible());
    }

    void quickSaveWritesFile()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        QSignalSpy saved(&e.ctl, &OverlayController::saved);
        QTest::keyClick(e.view(), Qt::Key_S, Qt::ControlModifier);
        QVERIFY(e.finished);
        QVERIFY(!e.wasCopied);
        const QStringList files = QDir(e.dir.path()).entryList({QStringLiteral("*.png")}, QDir::Files);
        QCOMPARE(files.size(), 1);
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.constFirst().constFirst().toString(), e.dir.filePath(files.first()));
        QCOMPARE(QImage(e.dir.filePath(files.first())).size(), QSize(101, 51));
    }

    void escapeFinishes()
    {
        Env e;
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QVERIFY(e.finished);
        QCOMPARE(e.finishCount, 1);
        QVERIFY(e.allHidden());
    }

    void wheelChangesThickness()
    {
        Env e;
        wheel(e.view(), {50, 50}, 120);
        QCOMPARE(e.ctl.style().thickness, 5);
        for (int i = 0; i < 50; ++i)
            wheel(e.view(), {50, 50}, 120);
        QCOMPARE(e.ctl.style().thickness, 40);
        for (int i = 0; i < 50; ++i)
            wheel(e.view(), {50, 50}, -120);
        QCOMPARE(e.ctl.style().thickness, 1);
    }

    void toolbarBackgroundClickDoesNotReachOverlay()
    {
        Env e;
        drag(e, {10, 10}, {110, 60});
        const QRect before = e.ctl.selection();
        clickWidget(e.ctl.toolbar(), {1, 1});
        QCOMPARE(e.ctl.selection(), before);
    }

    void toolbarClickWithCounterAddsNothing()
    {
        Env e;
        click(e, {100, 100}); // выделен весь левый монитор: панель внутри выделения
        QCOMPARE(e.ctl.selection(), QRect(0, 0, 400, 300));
        const auto* view = qobject_cast<ScreenView*>(e.ctl.toolbar()->parentWidget());
        QVERIFY(view);
        // Геометрия панели — в координатах её окна; переводим в координаты изображения.
        QVERIFY(e.ctl.toolbar()->geometry().translated(view->imageRect().topLeft()).intersects(e.ctl.selection()));
        QTest::keyClick(e.view(), Qt::Key_N);
        QCOMPARE(e.ctl.tool(), Tool::Counter);
        clickWidget(e.ctl.toolbar(), {1, 1});
        QVERIFY(e.ctl.document().annotations().isEmpty());
    }

    void digitKeysSelectPresets()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_3);
        QCOMPARE(e.ctl.style().thickness, 8);
        QTest::keyClick(e.view(), Qt::Key_5);
        QCOMPARE(e.ctl.style().thickness, 24);
    }

    void digitsGoIntoText()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        const int before = e.ctl.style().thickness;
        QTest::keyClicks(e.view(), QStringLiteral("12"));
        QCOMPARE(e.ctl.style().thickness, before);
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("12"));
    }

    void toolbarPresetChangesThickness()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("thickness-4"))->click();
        QCOMPARE(e.ctl.style().thickness, 24);
    }

    void wheelDirectionChangeResetsAccumulator()
    {
        Env e;
        QCOMPARE(e.ctl.style().thickness, 4);
        wheel(e.view(), {50, 50}, 100);
        QCOMPARE(e.ctl.style().thickness, 4);
        wheel(e.view(), {50, 50}, -120);
        QCOMPARE(e.ctl.style().thickness, 3);
    }

    void wheelOverToolbarStillChangesThickness()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        const int before = e.ctl.style().thickness;
        wheel(e.ctl.toolbar(), {1, 1}, 120);
        QCOMPARE(e.ctl.style().thickness, before + 1);
    }

    void smallWheelStepsAccumulate()
    {
        Env e;
        const int before = e.ctl.style().thickness;
        for (int i = 0; i < 2; ++i) {
            wheel(e.view(), {50, 50}, 60);
            if (i == 0)
                QCOMPARE(e.ctl.style().thickness, before);
        }
        QCOMPARE(e.ctl.style().thickness, before + 1);
    }

    void doubleClickDoesNotActAsSecondPress()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_N);
        click(e, {100, 100});
        mouse(e, QEvent::MouseButtonDblClick, {100, 100}, Qt::LeftButton, Qt::LeftButton);
        mouse(e, QEvent::MouseButtonRelease, {100, 100}, Qt::LeftButton, Qt::NoButton);
        QCOMPARE(e.ctl.document().annotations().size(), 1);
    }

    void drawRectAddsAnnotation()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {50, 50}, {150, 120});
        QCOMPARE(e.ctl.document().annotations().size(), 1);
        const Annotation& a = e.ctl.document().annotations().at(0);
        QCOMPARE(a.tool, Tool::Rect);
        QCOMPARE(a.points, (QVector<QPoint>{{50, 50}, {150, 120}}));
        QCOMPARE(a.style.color, Settings().color);
        QCOMPARE(e.ctl.result().pixel(40, 75), Settings().color.rgb()); // левая сторона x=50
        QVERIFY(e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("undo"))->isEnabled());
    }

    void shiftMakesSquare()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {50, 50}, {150, 120}, Qt::ShiftModifier);
        QCOMPARE(e.ctl.document().annotations().at(0).points.at(1), QPoint(150, 150));
    }

    void shiftSnapsArrow()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_A);
        drag(e, {50, 50}, {150, 58}, Qt::ShiftModifier);
        QCOMPARE(e.ctl.document().annotations().at(0).points.at(1), QPoint(150, 50));
    }

    void tinyShapesIgnored()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_R);
        click(e, {50, 50});
        QTest::keyClick(e.view(), Qt::Key_M);
        click(e, {60, 60});
        QTest::keyClick(e.view(), Qt::Key_L);
        click(e, {70, 70});
        QVERIFY(e.ctl.document().annotations().isEmpty());
    }

    void penStroke()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        const QRect selection = e.ctl.selection();
        QTest::keyClick(e.view(), Qt::Key_P);
        drag(e, {50, 50}, {100, 80});
        QCOMPARE(e.ctl.selection(), selection);
        QCOMPARE(e.ctl.document().annotations().size(), 1);
        QCOMPARE(e.ctl.document().annotations().at(0).tool, Tool::Pen);
        QCOMPARE(e.ctl.document().annotations().at(0).points.size(), 3);
    }

    void drawingOutsideSelectionIgnored()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {350, 250}, {380, 280});
        QVERIFY(e.ctl.document().annotations().isEmpty());
        QCOMPARE(e.ctl.selection(), QRect(10, 10, 291, 191));
    }

    void undoRedoKeys()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_R);
        drag(e, {50, 50}, {150, 120});
        QTest::keyClick(e.view(), Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(e.ctl.document().annotations().isEmpty());
        QTest::keyClick(e.view(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(e.ctl.document().annotations().size(), 1);
        QTest::keyClick(e.view(), Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(e.view(), Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(e.ctl.document().annotations().size(), 1);
    }

    void counterClicks()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_N);
        click(e, {60, 60});
        click(e, {80, 80});
        QCOMPARE(e.ctl.document().annotations().size(), 2);
        QCOMPARE(e.ctl.document().annotations().at(1).tool, Tool::Counter);
        QCOMPARE(e.ctl.document().nextCounterNumber(), 3);
    }

    void textEscapeKeepsOverlay()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QVERIFY(e.ctl.isEditingText());
        QTest::keyClicks(e.view(), QStringLiteral("ab"));
        QTest::keyClick(e.view(), Qt::Key_Backspace);
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QVERIFY(!e.ctl.isEditingText());
        QVERIFY(!e.finished);
        QVERIFY(e.allVisible());
        QCOMPARE(e.ctl.document().annotations().size(), 1);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("a"));
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QVERIFY(e.finished);
    }

    void textEnterIsNewline()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClicks(e.view(), QStringLiteral("a"));
        QTest::keyClick(e.view(), Qt::Key_Return);
        QTest::keyClicks(e.view(), QStringLiteral("b"));
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QVERIFY(!e.wasCopied);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("a\nb"));
    }

    void textLettersDontSwitchTool()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClicks(e.view(), QStringLiteral("pmv"));
        QCOMPARE(e.ctl.tool(), Tool::Text);
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("pmv"));
    }

    void textCyrillic()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        rawKey(e.view(), 0x0416, Qt::NoModifier, 47, QStringLiteral("ж"));
        rawKey(e.view(), 0x0417, Qt::NoModifier, 33, QStringLiteral("з")); // физическая P — не инструмент
        QCOMPARE(e.ctl.tool(), Tool::Text);
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("жз"));
    }

    void emptyTextDiscarded()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QVERIFY(e.ctl.document().annotations().isEmpty());
        QVERIFY(!e.finished);
    }

    void clickCommitsTextAndStartsNew()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClicks(e.view(), QStringLiteral("a"));
        click(e, {60, 120});
        QVERIFY(e.ctl.isEditingText());
        QTest::keyClicks(e.view(), QStringLiteral("b"));
        QTest::keyClick(e.view(), Qt::Key_Escape);
        QCOMPARE(e.ctl.document().annotations().size(), 2);
        QCOMPARE(e.ctl.document().annotations().at(1).points.at(0), QPoint(60, 120));
    }

    void ctrlCCommitsText()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClicks(e.view(), QStringLiteral("hi"));
        QTest::keyClick(e.view(), Qt::Key_C, Qt::ControlModifier);
        QVERIFY(e.wasCopied);
        QCOMPARE(e.ctl.document().annotations().at(0).text, QStringLiteral("hi"));
    }

    void toolSwitchCommitsText()
    {
        Env e;
        drag(e, {10, 10}, {300, 200});
        QTest::keyClick(e.view(), Qt::Key_T);
        click(e, {60, 60});
        QTest::keyClicks(e.view(), QStringLiteral("x"));
        e.ctl.toolbar()->findChild<QToolButton*>(QStringLiteral("tool-rect"))->click();
        QVERIFY(!e.ctl.isEditingText());
        QCOMPARE(e.ctl.tool(), Tool::Rect);
        QCOMPARE(e.ctl.document().annotations().size(), 1);
    }
};

QTEST_MAIN(TestOverlay)
#include "test_overlay.moc"
