#include <QtCore>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>

class Trilha : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap info READ info NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    QString folder, token, plan, error, color = "#FFD60A";
    QVariantMap data;
    QTimer timer;
    qint64 sent = 0;
    qint64 lastFreshMs = 0;
    bool acknowledged = false;
    bool write(const QByteArray &bytes) {
        QSaveFile file(folder+"trilha.cmd");
        if (file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit())
            return true;
        error=file.errorString();
        return false;
    }
public:
    explicit Trilha(QString logs): folder(logs) {
        connect(&timer,&QTimer::timeout,this,&Trilha::refresh);
        timer.start(800);
        refresh();
    }
    ~Trilha() { if (running()) write("stop"); }
    QString accent() const { return color; }
    bool running() const { return !token.isEmpty(); }
    QVariantMap info() const { return data; }
    void refresh() {
        QFile theme(QDir::homePath()+"/.local/state/omarchy/current/theme/colors.toml");
        if(theme.open(QIODevice::ReadOnly)){
            auto match=QRegularExpression("accent\\s*=\\s*['\"](#[a-fA-F0-9]{6})").match(QString::fromUtf8(theme.readAll()));
            if(match.hasMatch()) color=match.captured(1);
        }
        QFile f(folder+"trilha.tsv");
        QStringList lines;
        if(f.open(QIODevice::ReadOnly|QIODevice::Text))
            lines=QString::fromUtf8(f.read(4096)).split('\n',Qt::SkipEmptyParts);
        auto head=lines.value(0).split('\t');
        auto qnow=QDateTime::currentSecsSinceEpoch();
        auto qms=QDateTime::currentMSecsSinceEpoch();
        // O Lua reescreve trilha.tsv no lugar. Uma leitura parcial não é offline:
        // só é erro se persistir além da margem de tolerância.
        bool complete=head.size()==8 && lines.size()==16;
        QVariantList nodes;
        if(complete){
            for(int i=1;i<lines.size();++i){
                auto row=lines[i].split('\t');
                if(row.size()!=5){complete=false;break;}
                nodes.append(QVariantMap{{"kind",row[0]},{"label",row[1]},{"wx",row[2].toDouble()},
                                         {"wz",row[3].toDouble()},{"live",row[4]=="1"}});
            }
        }
        if(!complete){
            if(running()){
                if(!acknowledged && qnow-sent>5){
                    error=tr("Sem confirmação do cliente");stop();
                } else if(acknowledged && qms-lastFreshMs>3500){
                    error=tr("Cliente sem resposta");stop();
                }
            }
            return;
        }
        auto age=qnow-head.value(0).toLongLong();
        bool online=age>=0 && age<=4;
        if(online) lastFreshMs=qms;
        // Nova sessão do cliente (sem sessão ativa) limpa erro antigo.
        if(!running() && online && head.value(3).isEmpty()) error.clear();
        if(running()){
            if(online && head.value(3)==token) acknowledged=true;
            if(acknowledged && online && (head.value(3)!=token || head.value(4)!="1")){
                error=head.value(7).isEmpty()?tr("Cliente interrompeu"):head.value(7);
                stop();
            } else if(!acknowledged && qnow-sent>5){
                error=tr("Sem confirmação do cliente");stop();
            } else if(qms-lastFreshMs>3500){
                error=tr("Cliente sem resposta");stop();
            } else if(online && !write((QString::number(qnow)+" "+token+" "+plan).toLatin1())) stop();
        }
        data={{"online",online},{"status",!error.isEmpty()?error:online?head[7]:tr("Aguardando cliente-rota-1")},
              {"wx",head.value(1).toDouble()},{"wz",head.value(2).toDouble()},
              {"step",head.value(5).toInt()},{"count",head.value(6).toInt()},{"nodes",nodes}};
        emit changed();
    }
    Q_INVOKABLE void start(QVariantList points,int radius,QString flags){
        if(running() || !data.value("online").toBool() || points.isEmpty() || points.size()>64
            || radius<5 || radius>30 || !QRegularExpression("^[01]{3}$").match(flags).hasMatch()) return;
        plan=QString::number(radius)+" "+flags;
        for(auto &point:points){
            auto p=point.toMap();
            int x=p.value("wx").toInt(),z=p.value("wz").toInt();
            if(x<2002 || x>3026 || z< -3504 || z> -2480) return;
            plan+=QString(" %1,%2").arg(x).arg(z);
        }
        error.clear();
        acknowledged=false;
        sent=QDateTime::currentSecsSinceEpoch();
        lastFreshMs=QDateTime::currentMSecsSinceEpoch();
        token=QString::number(QDateTime::currentMSecsSinceEpoch());
        refresh();
    }
    Q_INVOKABLE void stop(){
        write("stop");
        token.clear();
        emit changed();
    }
signals:
    void changed();
};

int main(int argc,char **argv){
    QGuiApplication app(argc,argv);
    app.setDesktopFileName("trilha");
    app.setOrganizationName("ClassicPW");
    app.setApplicationName("Trilha");
    int account=1;
    auto args=app.arguments();
    if(args.size()>=3 && args[1]=="--conta") {
        bool ok=false;
        account=args[2].toInt(&ok);
        if(!ok || account<1 || account>32) return 2;
    }
    QLockFile lock(QDir::tempPath()+"/trilha-"+qgetenv("USER")+"-"+QString::number(account)+".lock");
    if(!lock.tryLock()) return 1;
    QQuickStyle::setStyle("Material");
    Trilha backend(QCoreApplication::applicationDirPath()+"/../../build/cliente-rota-"+QString::number(account)+"/logs/");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("bridge",&backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if(engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}
#include "main.moc"
