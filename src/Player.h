#pragma once
#include "PlaybackHistory.h"
#include "render/FramePacing.h"
#include <QObject>
#include <QTimer>
#include <QSize>
#include <QUrl>
#include <QVariantMap>
#include <mpv/client.h>
#include <atomic>

class Player : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY state)
    Q_PROPERTY(bool playing READ playing NOTIFY state)
    Q_PROPERTY(double position READ position NOTIFY timeChanged)
    Q_PROPERTY(double duration READ duration NOTIFY state)
    Q_PROPERTY(double speed READ speed NOTIFY state)
    Q_PROPERTY(double frameRate READ frameRate NOTIFY state)
    Q_PROPERTY(double displayAspect READ displayAspect NOTIFY displayAspectChanged)
    Q_PROPERTY(double volume READ volume NOTIFY state)
    Q_PROPERTY(QString title READ title NOTIFY state)
    Q_PROPERTY(QString renderer READ renderer NOTIFY state)
    Q_PROPERTY(QString pipeline READ pipeline NOTIFY state)
    Q_PROPERTY(QString stats READ stats NOTIFY state)
    Q_PROPERTY(bool rtxAvailable READ rtxAvailable NOTIFY state)
    Q_PROPERTY(bool rtxHdrAvailable READ rtxHdrAvailable NOTIFY state)
    Q_PROPERTY(QString rtxStatus READ rtxStatus NOTIFY state)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList subtitleTracks READ subtitleTracks NOTIFY tracksChanged)
    Q_PROPERTY(int selectedAudio READ selectedAudio NOTIFY tracksChanged)
    Q_PROPERTY(int selectedSubtitle READ selectedSubtitle NOTIFY tracksChanged)
    Q_PROPERTY(QString previewSource READ previewSource NOTIFY state)
    Q_PROPERTY(QString previewReferrer READ previewReferrer NOTIFY state)
public:
    explicit Player(bool safe);
    ~Player() override;
    mpv_handle *handle() const { return core; }
    bool ready() const { return initialized; }
    bool playing() const { return loaded && !paused; }
    void setDisplayOn(bool value) { displayOn=value; pacing.reset(); }
    void setVideoVisible(bool value);
    double position() const { return pos; }
    double duration() const { return total; }
    double volume() const { return vol; }
    double speed() const { return rate; }
    double frameRate() const { return telemetry.value("container-fps").toDouble(); }
    double displayAspect() const;
    QString title() const { return label; }
    QString renderer() const { return backend; }
    QString pipeline() const { return chain; }
    QString stats() const { return status; }
    bool rtxHdrAvailable() const { return nvidia && hdr; }
    bool rtxAvailable() const { return nvidia; }
    QString rtxStatus() const { return rtxInfo; }
    PlaybackHistory *history() { return &recent; }
    QVariantList audioTracks() const { return audioList; }
    QVariantList subtitleTracks() const { return subtitleList; }
    int selectedAudio() const { return aid; }
    int selectedSubtitle() const { return sid; }
    QString previewSource() const { return loaded && total > 0 ? media : QString(); }
    QString previewReferrer() const { return referrerUrl; }
    void renderReady(QString name, bool supportsRtx, bool outputHdr);
    void setOutputSize(QSize size);
    void setOptions(QVariantMap options, bool adaptive);
    Q_INVOKABLE void open(QString url, QString audio = {}, QString referrer = {}, QString name = {}, QString source = {});
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void setVolume(double value);
    Q_INVOKABLE void setSpeed(double value);
    Q_INVOKABLE void selectSubtitle(int id);
    Q_INVOKABLE void selectAudio(int id);
    Q_INVOKABLE void addSubtitle(QUrl url);
    Q_INVOKABLE void snapshotPosition();
    Q_INVOKABLE bool prepareClose();
signals:
    void stoppedForClose();
    void state();
    void timeChanged();
    void tracksChanged();
    void displayAspectChanged();
    void message(QString text);
    void finished();
    void requestOpen(QString url);
private:
    void drain();
    void set(const QString &key,const QString &value);
    void updateRtx();
    void refresh();
    void samplePacing();
    void resetPacing();
    void updateTracks(const mpv_node *tracks);
    void restoreTracks();
    void command(QStringList args, quint64 request = 0);
    mpv_handle *core = nullptr;
    std::atomic_bool queued{false};
    bool initialized=false, loaded=false, paused=true, nvidia=false, hdr=false, safeMode;
    bool closing=false;
    bool videoVisible=true;
#ifdef Q_OS_WIN
    bool displayOn=false; // Wait for the initial Windows power notification.
#else
    bool displayOn=true;
#endif
    double pos=0,total=0,rate=1,vol=100,resumeOnline=0;
    QString backend, label, status, chain, rtxInfo, filename, customTitle, currentRtx, audioToAdd;
    PlaybackHistory recent;
    QString media, referrerUrl, historySource;
    QStringList pending, subtitlesToAdd;
    QVariantList audioList, subtitleList;
    int aid = 0, sid = 0;
    quint64 loadingRequest = 0;
    quint64 trackRequest = 0;
    void checkWrite(quint64 request, int code);
    quint64 sequence = 0;
    QHash<quint64,QString> writes;
    QHash<QString,quint64> latest;
    QHash<QString,QString> telemetry;
    QVariantMap settings;
    FramePacing pacing;
    bool adaptive = false;
    QSize reducedAt;
    QSize output;
    QTimer rtxDelay;
};
