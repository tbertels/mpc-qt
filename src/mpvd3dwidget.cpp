#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <mpv/render_d3d11.h>

#include <QApplication>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPaintEngine>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "logger.h"
#include "mpvd3dwidget.h"
#include "widgets/logowidget.h"

using Microsoft::WRL::ComPtr;

struct MpvD3dWidget::D3dState {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swapChain;
    ComPtr<ID3D11RenderTargetView> renderTarget;
};

class MpvD3dLogoOverlay : public QWidget
{
public:
    MpvD3dLogoOverlay(LogoDrawer *logo, QWidget *parent)
        : QWidget(parent), logo(logo)
    {
        setAttribute(Qt::WA_NativeWindow);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAutoFillBackground(false);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        logo->paint(this);
    }

private:
    LogoDrawer *logo;
};

static void throwOnD3dFailure(HRESULT result, const char *operation)
{
    if (SUCCEEDED(result))
        return;

    QString message = QString("%1 failed with HRESULT 0x%2")
                          .arg(QString::fromLatin1(operation))
                          .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
    Logger::log("d3dwidget", message);
    throw std::runtime_error(message.toStdString());
}

static int physicalDimension(int logicalSize, qreal devicePixelRatio)
{
    return std::max(1, qCeil(logicalSize * devicePixelRatio));
}

MpvD3dWidget::MpvD3dWidget(MpvObject *object, QWidget *parent)
    : QWidget(parent), MpvWidgetInterface(object), d3d(std::make_unique<D3dState>())
{
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAutoFillBackground(false);
    setContextMenuPolicy(Qt::CustomContextMenu);

    logo = new LogoDrawer(this);
    connect(logo, &LogoDrawer::logoSize,
            mpvObject, &MpvObject::logoSizeChanged);
    logoOverlay = new MpvD3dLogoOverlay(logo, this);
    logoOverlay->setGeometry(rect());
    logoOverlay->show();

    connect(mpvObject, &MpvObject::playbackStarted,
            this, &MpvD3dWidget::self_playbackStarted);
}

MpvD3dWidget::~MpvD3dWidget()
{
    if (render) {
        ctrl->destroyRenderContext(render);
        render = nullptr;
    }
}

QWidget *MpvD3dWidget::self()
{
    return this;
}

void MpvD3dWidget::initMpv()
{
    D3D_FEATURE_LEVEL featureLevel;
    HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                       D3D11_SDK_VERSION, &d3d->device,
                                       &featureLevel, &d3d->context);
    throwOnD3dFailure(result, "D3D11CreateDevice");

    ComPtr<IDXGIDevice> dxgiDevice;
    throwOnD3dFailure(d3d->device.As(&dxgiDevice), "QueryInterface(IDXGIDevice)");
    ComPtr<IDXGIAdapter> adapter;
    throwOnD3dFailure(dxgiDevice->GetAdapter(&adapter), "IDXGIDevice::GetAdapter");
    ComPtr<IDXGIFactory> factory;
    throwOnD3dFailure(adapter->GetParent(IID_PPV_ARGS(&factory)),
                      "IDXGIAdapter::GetParent");

    DXGI_SWAP_CHAIN_DESC swapChainDesc = {};
    swapChainDesc.BufferDesc.Width = physicalDimension(width(), devicePixelRatioF());
    swapChainDesc.BufferDesc.Height = physicalDimension(height(), devicePixelRatioF());
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.BufferCount = 2;
    swapChainDesc.OutputWindow = reinterpret_cast<HWND>(winId());
    swapChainDesc.Windowed = TRUE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    throwOnD3dFailure(factory->CreateSwapChain(d3d->device.Get(), &swapChainDesc,
                                               &d3d->swapChain),
                      "IDXGIFactory::CreateSwapChain");
    throwOnD3dFailure(createRenderTarget(), "initializing D3D11 render target");

    mpv_d3d11_init_params d3dInit = { d3d->device.Get() };
    mpv_render_param params[] {
        { MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_D3D11) },
        { MPV_RENDER_PARAM_D3D11_INIT_PARAMS, &d3dInit },
        { MPV_RENDER_PARAM_INVALID, nullptr }
    };
    render = ctrl->createRenderContext(params);
    mpv_render_context_set_update_callback(render, MpvD3dWidget::render_update, this);
}

void MpvD3dWidget::setLogoUrl(const QString &filename)
{
    logo->setLogoUrl(filename);
    logo->resizeLogo(width(), height(), devicePixelRatioF());
    if (drawLogo)
        logoOverlay->update();
}

void MpvD3dWidget::setLogoBackground(const QColor &color)
{
    logo->setLogoBackground(color);
    if (drawLogo)
        logoOverlay->update();
}

void MpvD3dWidget::setDrawLogo(bool yes)
{
    drawLogo = yes;
    if (yes) {
        waitForRenderUpdate = false;
        renderUpdateReceived = false;
    }
    logoOverlay->setVisible(yes);
    if (!yes)
        update();
}

QPaintEngine *MpvD3dWidget::paintEngine() const
{
    return nullptr;
}

void MpvD3dWidget::paintEvent(QPaintEvent *)
{
    renderFrame();
}

void MpvD3dWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    logoOverlay->setGeometry(rect());
    logo->resizeLogo(width(), height(), devicePixelRatioF());
    resizeSwapChain();
}

void MpvD3dWidget::resizeSwapChain()
{
    if (!d3d->swapChain || width() <= 0 || height() <= 0)
        return;

    d3d->renderTarget.Reset();
    HRESULT result = d3d->swapChain->ResizeBuffers(
        0, physicalDimension(width(), devicePixelRatioF()),
        physicalDimension(height(), devicePixelRatioF()),
        DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(result)) {
        QString message = QString("IDXGISwapChain::ResizeBuffers failed with HRESULT 0x%1")
                              .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
        Logger::log(logModule, message);
        return;
    }
    result = createRenderTarget();
    if (FAILED(result)) {
        Logger::log(logModule, QString("Could not recreate D3D11 render target (HRESULT 0x%1)")
                                  .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
        return;
    }
    update();
}

long MpvD3dWidget::createRenderTarget()
{
    d3d->renderTarget.Reset();
    ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT result = d3d->swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(result))
        return result;

    result = d3d->device->CreateRenderTargetView(backBuffer.Get(), nullptr,
                                                  &d3d->renderTarget);
    return result;
}

void MpvD3dWidget::renderFrame()
{
    if (!render || !d3d->swapChain)
        return;

    if (!d3d->renderTarget) {
        HRESULT result = createRenderTarget();
        if (FAILED(result)) {
            if (!renderErrorLogged) {
                Logger::log(logModule, QString("Could not initialize D3D11 render target (HRESULT 0x%1)")
                                          .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
                renderErrorLogged = true;
            }
            return;
        }
    }

    constexpr float black[] = { 0.0f, 0.0f, 0.0f, 1.0f };
    d3d->context->ClearRenderTargetView(d3d->renderTarget.Get(), black);

    ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT result = d3d->swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(result)) {
        if (!renderErrorLogged) {
            Logger::log(logModule, QString("IDXGISwapChain::GetBuffer failed with HRESULT 0x%1")
                                      .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
            renderErrorLogged = true;
        }
        return;
    }

    mpv_d3d11_fbo fbo = { backBuffer.Get() };
    mpv_render_param params[] {
        { MPV_RENDER_PARAM_D3D11_FBO, &fbo },
        { MPV_RENDER_PARAM_INVALID, nullptr }
    };
    mpv_render_context_render(render, params);
    d3d->context->ClearState();
    result = d3d->swapChain->Present(1, 0);
    if (FAILED(result)) {
        if (!renderErrorLogged) {
            Logger::log(logModule, QString("IDXGISwapChain::Present failed with HRESULT 0x%1")
                                      .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
            renderErrorLogged = true;
        }
        return;
    }
    mpv_render_context_report_swap(render);
    if (waitForRenderUpdate && renderUpdateReceived) {
        waitForRenderUpdate = false;
        setDrawLogo(false);
    }
}

void MpvD3dWidget::mouseMoveEvent(QMouseEvent *event)
{
    MpvWidgetInterface::mouseMoveEvent(this, event);
}

void MpvD3dWidget::mousePressEvent(QMouseEvent *event)
{
    MpvWidgetInterface::mousePressEvent(this, event);
    QWidget::mousePressEvent(event);
    MpvWidgetInterface::startSystemResize(this);
}

void MpvD3dWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (!MpvWidgetInterface::mouseReleaseEvent(event))
        QWidget::mouseReleaseEvent(event);
}

void MpvD3dWidget::keyPressEvent(QKeyEvent *event)
{
    MpvWidgetInterface::keyPressEvent(event);
}

void MpvD3dWidget::keyReleaseEvent(QKeyEvent *event)
{
    MpvWidgetInterface::keyReleaseEvent(event);
}

void MpvD3dWidget::render_update(void *ctx)
{
    auto widget = static_cast<MpvD3dWidget *>(ctx);
    QMetaObject::invokeMethod(widget, [widget]() {
        widget->maybeUpdate();
    });
}

void MpvD3dWidget::maybeUpdate()
{
    if (waitForRenderUpdate)
        renderUpdateReceived = true;
    if (window()->isMinimized())
        renderFrame();
    else
        update();
}

void MpvD3dWidget::self_playbackStarted()
{
    waitForRenderUpdate = true;
    renderUpdateReceived = false;
}
