#ifndef MPVD3DWIDGET_H
#define MPVD3DWIDGET_H

#include <QWidget>
#include <memory>

#include "mpvwidget.h"

class QPaintEngine;
class LogoDrawer;
class MpvD3dLogoOverlay;

class MpvD3dWidget : public QWidget, public MpvWidgetInterface
{
    Q_OBJECT
    Q_INTERFACES(MpvWidgetInterface)

public:
    explicit MpvD3dWidget(MpvObject *object, QWidget *parent = nullptr);
    ~MpvD3dWidget();

    QWidget *self() override;
    void initMpv() override;
    void setLogoUrl(const QString &filename) override;
    void setLogoBackground(const QColor &color) override;
    void setDrawLogo(bool yes) override;

protected:
    QPaintEngine *paintEngine() const override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private:
    struct D3dState;
    static void render_update(void *ctx);
    void maybeUpdate();
    void renderFrame();
    long createRenderTarget();
    void resizeSwapChain();
    void self_playbackStarted();

    static constexpr char logModule[] = "d3dwidget";
    std::unique_ptr<D3dState> d3d;
    mpv_render_context *render = nullptr;
    LogoDrawer *logo = nullptr;
    MpvD3dLogoOverlay *logoOverlay = nullptr;
    bool drawLogo = true;
    bool waitForRenderUpdate = false;
    bool renderUpdateReceived = false;
    bool renderErrorLogged = false;
};

#endif // MPVD3DWIDGET_H
