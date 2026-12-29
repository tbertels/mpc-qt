#ifndef LOGOWIDGET_H
#define LOGOWIDGET_H

#include <QObject>
#include <QWidget>

class LogoDrawer : public QObject {
    Q_OBJECT
public:
    explicit LogoDrawer(QObject *parent = nullptr);
    ~LogoDrawer();
    void setLogoUrl(const QString &filename);
    void setLogoBackground(const QColor &color);
    void resizeLogo(int w, int h, qreal pixelRatio);
    void paint(QWidget *widget);

signals:
    void logoSize(QSize size);

private:
    void regenerateTexture();

private:
    QRectF logoLocation;
    QImage logo;
    QString logoUrl;
    QColor logoBackground;
};

class LogoWidget : public QWidget {
    Q_OBJECT
public:
    explicit LogoWidget(QWidget *parent = nullptr);
    void setLogo(const QString &filename);
    void setLogoBackground(const QColor &color);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    LogoDrawer *logoDrawer = nullptr;
};

#endif // LOGOWIDGET_H
