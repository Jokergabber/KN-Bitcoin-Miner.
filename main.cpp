#include "target.h"
#include "thermal.h"
#include "mining_logic.h"
#include "app_logic.h"
#include "stats_logic.h"
#include "qa_logic.h"
#include "wallet_logic.h"
#include "lhm_logic.h"
#include "stratum_logic.h"
#include "monero_logic.h"
#include "xelis_logic.h"
#include "randomx_engine.h"
#include <memory>
#include "gpu_opencl.h"
#include "cpu_detect.h"
#include <chrono>
#include <algorithm>
#include <cmath>
#include <QtWidgets>
#include <QtNetwork>
#include <openssl/sha.h>
#include <atomic>
#include <thread>
#include <vector>
#include <cstdint>
#include <cstring>
extern "C" uint32_t scan(const unsigned char*,const unsigned char*,uint32_t,uint32_t,uint32_t*,uint32_t);
extern "C" uint32_t scan_counted(const unsigned char*,const unsigned char*,uint32_t,uint32_t,uint32_t*,uint32_t,uint32_t*);
// Etappe 13: Spinboxen/Combos in der Scrollfläche dürfen ihren Wert
// nicht per Mausrad ändern, wenn der Nutzer nur die Seite scrollt
// (Kevin: LHM-Port 8085 -> 8091, GPU-Last 96 -> 70 %, CPU-Limit 30 %).
// Das Rad scrollt dann die Seite; Werte ändern sich nur per Klick/
// Tastatur nach Fokus.
class WheelGuard: public QObject {
public: explicit WheelGuard(QObject*parent=nullptr):QObject(parent){}
protected: bool eventFilter(QObject*obj,QEvent*ev)override{if(ev->type()==QEvent::Wheel){ev->ignore();return true;}return QObject::eventFilter(obj,ev);}
};
class HistoryGraph: public QWidget {
 const kn::HashrateHistory* history=nullptr; QString unit="MH/s";
public: explicit HistoryGraph(QWidget*parent=nullptr):QWidget(parent){setMinimumHeight(90);}
 void setHistory(const kn::HashrateHistory*h){history=h;update();} void setUnit(const QString&u){unit=u;update();}
protected: void paintEvent(QPaintEvent*)override{QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);QRectF area=rect().adjusted(8,8,-8,-18);painter.setPen(QColor("#8a94a6"));painter.drawRect(area);painter.setPen(QColor("#eeeeee"));if(!history||history->size()<2){painter.drawText(rect(),Qt::AlignCenter,"Hashrate-Verlauf: noch keine Daten (startet mit dem Mining)");return;}double maxV=qMax(0.0001,history->maxValue());auto values=history->values();QPolygonF line;for(size_t i=0;i<values.size();++i){double x=area.left()+area.width()*double(i)/double(values.size()-1);double y=area.bottom()-area.height()*(values[i]/maxV);line<<QPointF(x,y);}painter.setPen(QPen(QColor("#4fc3f7"),2));painter.drawPolyline(line);painter.setPen(QColor("#eeeeee"));painter.drawText(QPointF(8,height()-4),QString("Hashrate-Verlauf (%3), max %1, aktuell %2").arg(maxV,0,'f',4).arg(history->latest(),0,'f',4).arg(unit));}
};
class Window: public QWidget {
 QLineEdit *host=new QLineEdit,*worker=new QLineEdit,*pass=new QLineEdit("x"); QSpinBox *port=new QSpinBox,*threads=new QSpinBox; QCheckBox *tls=new QCheckBox("TLS"); QLabel *status=new QLabel("Offline"),*rate=new QLabel("0 MH/s"),*statsLabel=new QLabel("Akzeptiert: 0 | Abgelehnt: 0 | Veraltet: 0"); QPlainTextEdit *log=new QPlainTextEdit; QPushButton *start=new QPushButton("Mining starten"),*stop=new QPushButton("Stoppen"); QSslSocket sock; QTimer timer,retry,thermalTimer; QProcess sensor; QElapsedTimer sampleAge; double temperature=-1; QLabel *tempLabel=new QLabel("Sensor wird gesucht"); QSpinBox *tempLimit=new QSpinBox; bool requested=false; int attempts=0; QComboBox *profile=new QComboBox; QCheckBox *reconnect=new QCheckBox("Automatisch erneut verbinden"); QDoubleSpinBox *watts=new QDoubleSpinBox,*price=new QDoubleSpinBox; QLabel *cost=new QLabel; QByteArray en1; int enSize=0; kn::Session session; double difficulty=1; QJsonArray job; std::atomic<bool> cancel{true}; std::atomic<quint64> hashes{0}; std::vector<std::thread> pool; quint64 generation=0; int seq=10; kn::MiningStats stats; QElapsedTimer miningClock; QSet<int> pending; QComboBox *poolBox=new QComboBox; QPushButton *addPool=new QPushButton("Pool hinzufügen"),*removePool=new QPushButton("Pool entfernen"); QLabel *activePoolLabel=new QLabel("Aktiver Pool: –"); QSpinBox *failoverReturn=new QSpinBox; std::vector<kn::PoolProfile> pools; kn::PoolFailover failover; QTimer connectTimer,returnTimer; bool intentionalSwitch=false; bool lostHandled=false; QLabel *cpuLabel=new QLabel,*dashboardLabel=new QLabel("Hashrate aktuell/Ø/max: –"),*configLabel=new QLabel,*etaLabel=new QLabel; QElapsedTimer rateClock; qint64 lastRateMs=0; int activeThreads=0; QPushButton *benchmarkButton=new QPushButton("Benchmark starten (lokal, kein Mining)"); QLabel *benchmarkLabel=new QLabel("Benchmark: noch keiner"); QSpinBox *cpuLimit=new QSpinBox; kn::CpuInfo cpuInfo=kn::detectCpu(); std::atomic<int> dutyPercent{100}; double maxRate=0; bool benchmarkRunning=false; double benchmarkMhps=0; int benchmarkThreadsSaved=0; QLabel *gpuLabel=new QLabel("GPU: wird gesucht …"),*gpuStatusLabel=new QLabel,*financeLabel=new QLabel,*lifetimeLabel=new QLabel; QCheckBox *gpuCheck=new QCheckBox("GPU-Mining aktivieren (experimentell, Standard: aus)"); QSpinBox *gpuTempLimit=new QSpinBox,*gpuLoad=new QSpinBox; QPushButton *gpuSelfTestButton=new QPushButton("GPU-Selbsttest starten (lokal, kein Mining)"),*exportCsvButton=new QPushButton("Statistik als CSV exportieren"),*exportJsonButton=new QPushButton("Statistik als JSON exportieren"); kn::OpenClRuntime gpuRuntime; std::vector<kn::GpuDeviceInfo> gpuDevices; int gpuSelected=-1; bool gpuSelfTestPassed=false; kn::HashrateHistory history{180}; HistoryGraph *graph=new HistoryGraph; QDoubleSpinBox *difficultyInput=new QDoubleSpinBox,*rewardInput=new QDoubleSpinBox,*btcPriceInput=new QDoubleSpinBox; kn::LifetimeStats lifetime; kn::SessionSnapshot sessionSnapshot; int tickCount=0; std::thread gpuSelfTestThread; std::thread benchmarkThread; kn::LineBuffer lineBuffer; QPushButton *exportSettingsButton=new QPushButton("Einstellungen exportieren (ohne Passwort)"),*importSettingsButton=new QPushButton("Einstellungen importieren"),*resetSettingsButton=new QPushButton("Standardwerte wiederherstellen"); QLabel *versionLabel=new QLabel; QLabel *walletLabel=new QLabel; QPushButton *setupButton=new QPushButton("Ersteinrichtung: Pool und Wallet einrichten"); QProcess gpuSensor; QElapsedTimer gpuSampleAge; double gpuTemperature=-1; std::thread gpuThread; std::atomic<bool> gpuCancel{true}; std::atomic<int> gpuDecisionSnapshot{static_cast<int>(kn::GpuDecision::Disabled)}; QNetworkAccessManager lhmNet; QNetworkReply *lhmReply=nullptr; QLineEdit *lhmHostEdit=new QLineEdit("localhost"),*cpuSensorEdit=new QLineEdit,*gpuSensorEdit=new QLineEdit; QSpinBox *lhmPortEdit=new QSpinBox; QLabel *sensorInfoLabel=new QLabel("Temperatursensor: wird gesucht …"); QPushButton *sensorTestButton=new QPushButton("Sensor-Verbindung testen (LibreHardwareMonitor data.json)"); QString cpuSensorName,gpuSensorName,sensorSource,sensorProblem="noch kein Messwert"; QCheckBox *stratumDebugCheck=new QCheckBox("Stratum-Debug ins Log (Passwort/Worker werden maskiert)"); QPushButton *sensorListButton=new QPushButton("Alle Temperatursensoren ins Log schreiben"); QString lastSensorList; int subscribeFailures=0;
 // Etappe 14: Monero/RandomX mode. Same socket/stats/thermal guard,
 // CryptoNote stratum dialect + RandomX engine instead of SHA-256d.
 QComboBox *coinBox=new QComboBox; QLineEdit *moneroHost=new QLineEdit,*moneroAddress=new QLineEdit,*moneroWorker=new QLineEdit("LX15Pro"); QSpinBox *moneroPort=new QSpinBox; QCheckBox *moneroTls=new QCheckBox("TLS (Monero-Pool)"),*moneroFast=new QCheckBox("RandomX Fast-Mode (Dataset ~2 GB RAM, schneller; sonst Light-Mode 256 MB)"); QLabel *moneroAddressLabel=new QLabel;
 bool moneroMode() const { return coinBox->currentIndex()==1||coinBox->currentIndex()==3; }
 bool xelisMode() const { return coinBox->currentIndex()==2||coinBox->currentIndex()==3; }
 bool dualMode() const { return coinBox->currentIndex()==3; }
 // Etappe 15: Xelis + Dual. Second socket/stats/workers so Monero and
 // Xelis run side by side with separate counters; the shared thermal
 // guard (checkThermal/closeMining) stops both (fail-closed).
 QLineEdit *xelisHost=new QLineEdit,*xelisAddress=new QLineEdit,*xelisWorker=new QLineEdit("LX15Pro");
 QSpinBox *xelisPort=new QSpinBox,*dualMoneroThreads=new QSpinBox,*dualXelisThreads=new QSpinBox;
 QCheckBox *xelisTls=new QCheckBox("TLS (Xelis-Pool)");
 QLabel *xelisAddressLabel=new QLabel,*dualHintLabel=new QLabel;
 QSslSocket sock2; QTimer retryXelis,connectTimerXelis;
 kn::LineBuffer lineBuffer2; QSet<int> pending2; int seq2=10; int attempts2=0;
 bool intentionalSwitch2=false; bool lostHandled2=false;
 kn::XelisJob xelJob; kn::XelisSubscribeResult xelSub;
 bool xelSubscribed=false; bool xelAuthorized=false; uint64_t xelDifficulty=0;
 kn::MiningStats xelisStats; std::atomic<quint64> xelisHashes{0};
 std::vector<std::thread> xelisPool; std::atomic<bool> xelisCancel{true};
 quint64 xelisGeneration=0; double xelisBenchmarkHps=0; double xelisMaxRate=0;
 int moneroThreadCount() const { return dualMode()?dualMoneroThreads->value():threads->value(); }
 int xelisThreadCount() const { return dualMode()?dualXelisThreads->value():threads->value(); }
 QString xmrSessionId; kn::MoneroJob xmrJob; bool xmrLoggedIn=false;
 std::shared_ptr<kn::RandomXEngine> xmrEngine; bool xmrEngineFast=false;
 std::thread xmrInitThread; std::atomic<bool> xmrInitRunning{false};
 QTimer keepaliveTimer; double moneroBenchmarkKhps=0;
 void send(QString method,QJsonArray params,int id){
  if(sock.state()!=QAbstractSocket::ConnectedState)return;
  QByteArray wire=QJsonDocument(QJsonObject{{"id",id},{"method",method},{"params",params}}).toJson(QJsonDocument::Compact);
  if(stratumDebugCheck->isChecked()){
   QJsonArray shown=params;
   if(method=="mining.authorize"&&shown.size()>=2){shown[0]=QString::fromStdString(kn::maskWorker(worker->text().toStdString()));shown[1]="***";}
   if(method=="mining.submit"&&!shown.isEmpty())shown[0]=QString::fromStdString(kn::maskWorker(worker->text().toStdString()));
   logLine("Stratum -> "+QString::fromUtf8(QJsonDocument(QJsonObject{{"id",id},{"method",method},{"params",shown}}).toJson(QJsonDocument::Compact)));
  }
  sock.write(wire+'\n');
 }
 void sendResponse(const kn::StratumMessage&req,const QJsonValue&result,bool isError=false){
  if(sock.state()!=QAbstractSocket::ConnectedState)return;
  QJsonObject obj;
  if(req.idIsString)obj["id"]=QString::fromStdString(req.idText);else obj["id"]=qint64(req.id);
  if(isError){obj["result"]=QJsonValue::Null;obj["error"]=result;}
  else{obj["result"]=result;obj["error"]=QJsonValue::Null;}
  QByteArray wire=QJsonDocument(obj).toJson(QJsonDocument::Compact);
  if(stratumDebugCheck->isChecked())logLine("Stratum -> "+QString::fromUtf8(wire));
  sock.write(wire+'\n');
 }
 static QJsonValue toQtJson(const kn::StratumJson&v){
  using JT=kn::StratumJson::Type;
  switch(v.type){
   case JT::Bool:return v.boolean;
   case JT::Number:return v.number;
   case JT::String:return QString::fromStdString(v.str);
   case JT::Array:{QJsonArray a;for(auto&e:v.array)a.append(toQtJson(e));return a;}
   case JT::Object:{QJsonObject o;for(auto&kv:v.object)o[QString::fromStdString(kv.first)]=toQtJson(kv.second);return o;}
   case JT::Null:return QJsonValue::Null;
  }
  return QJsonValue::Null;
 }
 QString logPath(){auto dir=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(dir);return dir+"/knminer.log";}
 // Fehlerlog: GUI (begrenzt) + Datei (rotierend, max. 1 MiB + eine alte
 // Datei). Passwort wird redigiert, Steuerzeichen entfernt (qa_logic.h).
 void logLine(const QString&msg){QString clean=QString::fromStdString(kn::sanitizeLogLine(msg.toStdString(),pass->text().toStdString()));QString stamped=QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss ")+clean;log->appendPlainText(stamped);QString path=logPath();QFileInfo info(path);if(kn::shouldRotateLog(info.exists()?info.size():0,stamped.size()+1)){QFile::remove(path+".1");QFile::rename(path,path+".1");}QFile f(path);if(f.open(QIODevice::Append|QIODevice::Text))f.write(stamped.toUtf8()+'\n');}
 void halt(){++generation;cancel=true;gpuCancel=true;for(auto &t:pool)if(t.joinable())t.join();pool.clear();if(gpuThread.joinable())gpuThread.join();}
 void haltXelis(){++xelisGeneration;xelisCancel=true;for(auto &t:xelisPool)if(t.joinable())t.join();xelisPool.clear();}
 void closeMining(){if(requested){accumulateLifetime();saveLifetime();}requested=false;retry.stop();retryXelis.stop();connectTimer.stop();connectTimerXelis.stop();returnTimer.stop();keepaliveTimer.stop();halt();haltXelis();intentionalSwitch=true;intentionalSwitch2=true;sock.abort();sock2.abort();xelSubscribed=false;xelAuthorized=false;xelJob=kn::XelisJob{};pending2.clear();session.reset();en1.clear();enSize=0;job={};pending.clear();xmrLoggedIn=false;xmrSessionId.clear();xmrJob=kn::MoneroJob{};status->setText("Offline");activePoolLabel->setText("Aktiver Pool: –");start->setEnabled(true);coinBox->setEnabled(true);}
 void applyPool(const kn::PoolProfile&p){host->setText(QString::fromStdString(p.host));port->setValue(p.port);tls->setChecked(p.tls);if(!p.worker.empty())worker->setText(QString::fromStdString(p.worker));activePoolLabel->setText(QString("Aktiver Pool: %1 (%2:%3%4)").arg(QString::fromStdString(p.name),QString::fromStdString(p.host)).arg(p.port).arg(p.tls?", TLS":""));}
 void refreshPoolBox(const QString&select=QString()){QSignalBlocker block(poolBox);poolBox->clear();int idx=-1;for(size_t i=0;i<pools.size();++i){poolBox->addItem(QString::fromStdString(pools[i].name));if(QString::fromStdString(pools[i].name)==select)idx=int(i);}if(idx>=0)poolBox->setCurrentIndex(idx);removePool->setEnabled(pools.size()>1);}
 void syncFieldsToSelected(){int i=poolBox->currentIndex();if(i<0||i>=int(pools.size()))return;pools[size_t(i)].host=host->text().toStdString();pools[size_t(i)].port=port->value();pools[size_t(i)].tls=tls->isChecked();pools[size_t(i)].worker=worker->text().toStdString();for(size_t k=0;k<pools.size();++k)pools[k].priority=int(k)*10;}
 void rebuildFailover(){syncFieldsToSelected();auto enabled=kn::enabledPools(pools);if(enabled.empty()&&!host->text().isEmpty()){kn::PoolProfile p;p.name="Pool 1";p.host=host->text().toStdString();p.port=port->value();p.tls=tls->isChecked();p.worker=worker->text().toStdString();enabled={p};}failover.configure(enabled,int64_t(failoverReturn->value())*60000);QString sel=poolBox->currentText();auto en=kn::enabledPools(pools);for(size_t i=0;i<en.size();++i)if(QString::fromStdString(en[i].name)==sel)failover.select(int(i),0);}
 void failoverToNext(kn::PoolFailure kind){lostHandled=true;halt();session.reset();en1.clear();enSize=0;job={};pending.clear();connectTimer.stop();returnTimer.stop();intentionalSwitch=true;sock.abort();if(!requested)return;if(!reconnect->isChecked()){closeMining();return;}int idx=failover.onFailure(kind,QDateTime::currentMSecsSinceEpoch());int delay=failover.nextDelayMs();attempts=failover.consecutiveFailures();if(idx>=0&&failover.current()){applyPool(*failover.current());logLine(QString("Poolwechsel zu %1, neuer Versuch in %2 s.").arg(QString::fromStdString(failover.current()->name)).arg(delay/1000));}retry.start(delay);status->setText(QString("Neuer Versuch in %1 s").arg(delay/1000));}
 int baseDuty(){return kn::profilePlan(profile->currentIndex(),threads->maximum(),threads->value(),cpuLimit->value()).dutyPercent;}
 bool safe(){return kn::thermalDecision(temperature,tempLimit->value(),sampleAge.isValid()?sampleAge.elapsed():-1,12000)==kn::ThermalDecision::Safe;}
 QString fmtTemp(double v){return QLocale(QLocale::German).toString(v,'f',1);}
 void checkThermal(){dutyPercent=kn::throttledDutyPercent(temperature,tempLimit->value(),sampleAge.isValid()&&sampleAge.elapsed()<=12000,baseDuty());auto decision=kn::thermalDecision(temperature,tempLimit->value(),sampleAge.isValid()?sampleAge.elapsed():-1,12000);QString sensorText=cpuSensorName.isEmpty()?QString():QString(" – Sensor: %1%2").arg(cpuSensorName,sensorSource.isEmpty()?QString():QString(" (%1)").arg(sensorSource));if(decision==kn::ThermalDecision::Safe)tempLabel->setText(QString("CPU: %1 °C%2").arg(fmtTemp(temperature),sensorText));else if(decision==kn::ThermalDecision::OverLimit)tempLabel->setText(QString("CPU: %1 °C – Temperaturgrenze %2 °C erreicht, Mining blockiert%3").arg(fmtTemp(temperature)).arg(tempLimit->value()).arg(sensorText));else if(decision==kn::ThermalDecision::Stale)tempLabel->setText(QString("CPU-Temperatur veraltet (%1 °C, %2) – Mining blockiert (fail-closed)").arg(fmtTemp(temperature),sensorProblem));else tempLabel->setText(QString("Kein sicherer CPU-Temperaturwert: %1 – Mining blockiert (fail-closed)").arg(sensorProblem));tempLabel->setWordWrap(true);if(requested&&!safe()){logLine("Sicherheitsstopp: Temperatur oder Sensor nicht sicher ("+sensorProblem+").");closeMining();}}
 // WMI bleibt nur Fallback: Bei Kevin lieferte WMI nichts, waehrend der
 // LHM-Webserver data.json gueltige Werte hatte (Etappe 11).
 void pollWmiCpu(){if(sensor.state()!=QProcess::NotRunning)return;
#ifdef Q_OS_WIN
 sensor.start("powershell.exe",{"-NoProfile","-NonInteractive","-Command","$ErrorActionPreference='Stop'; $s=Get-CimInstance -Namespace root/LibreHardwareMonitor -ClassName Sensor | Where-Object { $_.SensorType -eq 'Temperature' -and $_.Identifier -match '/amdcpu/|/intelcpu/' }; if($s){($s | Measure-Object Value -Maximum).Maximum.ToString([Globalization.CultureInfo]::InvariantCulture)}"});
#endif
 }
 void pollSensor(){checkThermal();if(lhmReply)return;QUrl url;url.setScheme("http");url.setHost(lhmHostEdit->text().trimmed());url.setPort(lhmPortEdit->value());url.setPath("/data.json");QNetworkRequest request(url);request.setTransferTimeout(2500);request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);lhmReply=lhmNet.get(request);connect(lhmReply,&QNetworkReply::finished,this,[this,url]{QNetworkReply*reply=lhmReply;lhmReply=nullptr;reply->deleteLater();if(reply->error()!=QNetworkReply::NoError){sensorProblem=QString("LibreHardwareMonitor unter %1 nicht erreichbar (%2). %3 WMI-Fallback wird versucht; Mining bleibt ohne frischen Wert blockiert (fail-closed).").arg(url.toString(),reply->errorString(),QString::fromStdString(kn::lhmPortHint(lhmPortEdit->value())));sensorInfoLabel->setText("Temperatursensor: "+sensorProblem);pollWmiCpu();pollGpuSensor();checkThermal();refreshGpuStatus();return;}QByteArray body=reply->read(qint64(kn::kMaxLhmJsonBytes)+1);auto result=kn::parseLhmDataJson(std::string_view(body.constData(),size_t(body.size())),cpuSensorEdit->text().trimmed().toStdString(),gpuSensorEdit->text().trimmed().toStdString());bool cpuOk=result.cpuStatus==kn::LhmStatus::Ok&&result.cpu.valid;bool gpuOk=result.gpuStatus==kn::LhmStatus::Ok&&result.gpu.valid;if(cpuOk){temperature=result.cpu.valueC;cpuSensorName=QString::fromStdString(result.cpu.sensorName)+" ["+QString::fromStdString(result.cpu.sensorId)+"]";sensorSource="data.json";sampleAge.restart();sensorProblem="Messwert frisch";}else{sensorProblem=QString("%1 (CPU). WMI-Fallback wird versucht.").arg(QString::fromUtf8(kn::lhmStatusText(result.cpuStatus)));pollWmiCpu();}if(gpuOk){gpuTemperature=result.gpu.valueC;gpuSensorName=QString::fromStdString(result.gpu.sensorName)+" ["+QString::fromStdString(result.gpu.sensorId)+"]";gpuSampleAge.restart();}else pollGpuSensor();sensorInfoLabel->setText(QString("Temperatursensor: %1 | CPU: %2 | GPU: %3 | %4 Temperatursensoren in data.json").arg(url.toString(),cpuOk?QString("%1 °C (%2)").arg(fmtTemp(temperature),cpuSensorName):QString::fromUtf8(kn::lhmStatusText(result.cpuStatus)),gpuOk?QString("%1 °C (%2)").arg(fmtTemp(gpuTemperature),gpuSensorName):QString::fromUtf8(kn::lhmStatusText(result.gpuStatus))).arg(qulonglong(result.temperatureSensorsSeen)));sensorInfoLabel->setWordWrap(true);
QStringList sensorLines;
for(auto&info:result.allTemperatureSensors)sensorLines<<QString("%1 [%2] %3 °C (%4, Hardware: %5)").arg(QString::fromStdString(info.sensorName),QString::fromStdString(info.sensorId),info.plausible?fmtTemp(info.valueC):QString("?"),QString::fromStdString(info.classification),QString::fromStdString(info.hardwareName.empty()?info.hardwareId:info.hardwareName));
QString joined=sensorLines.join(" | ");
if(!gpuOk&&joined!=lastSensorList){lastSensorList=joined;logLine(QString("GPU-Temperatur: kein GPU-Sensor in data.json (%1 Temperatursensoren gefunden). GPU-Mining bleibt aus Sicherheitsgründen deaktiviert. Gefundene Sensoren:").arg(qulonglong(result.temperatureSensorsSeen)));for(auto&line:sensorLines)logLine("  Sensor: "+line);logLine("Falls die GPU unter anderem Namen läuft: Sensor-ID oben kopieren und als GPU-Sensor-ID eintragen, oder diesen Log-Auszug weitergeben.");}
checkThermal();refreshGpuStatus();});}

 void sendMonero(const std::string& wire){
  if(sock.state()!=QAbstractSocket::ConnectedState)return;
  if(stratumDebugCheck->isChecked()){
   QString shown=QString::fromStdString(wire);
   shown.replace(moneroAddress->text().trimmed(),QString::fromStdString(kn::maskWorker(moneroAddress->text().trimmed().toStdString())));
   logLine("Monero-Stratum -> "+shown);
  }
  sock.write(QByteArray::fromStdString(wire)+'\n');
 }
 QString formatEtaSeconds(double sec){
  if(sec<=0||!std::isfinite(sec))return "unbekannt";
  if(sec<120)return QString("ca. %1 s").arg(sec,0,'f',0);
  if(sec<7200)return QString("ca. %1 min").arg(sec/60,0,'f',1);
  if(sec<172800)return QString("ca. %1 h").arg(sec/3600,0,'f',1);
  return QString("ca. %1 Tage").arg(sec/86400,0,'f',1);
 }
 void submitMoneroShare(quint64 g,const QString& jobId,const QString& nonceHex,const QString& resultHex){
  if(g!=generation||cancel||!xmrJob.ok||QString::fromStdString(xmrJob.jobId)!=jobId){++stats.stale;return;}
  if(!requested||!xmrLoggedIn||!safe()||sock.state()!=QAbstractSocket::ConnectedState){++stats.stale;logLine("Monero-Share verworfen: Sitzung nicht aktiv/thermisch sicher.");return;}
  if(pending.size()>=int(kn::kMaxPendingShares)){++stats.stale;logLine("Monero-Share verworfen: zu viele offene Submit-Anfragen.");return;}
  do{seq=seq>=2000000000?10:seq+1;}while(pending.contains(seq));
  int id=seq;pending.insert(id);++stats.submitted;
  sendMonero(kn::moneroSubmitMessage(id,xmrSessionId.toStdString(),jobId.toStdString(),nonceHex.toStdString(),resultHex.toStdString()));
 }
 void startMoneroWorkers(){
  if(!requested||!xmrLoggedIn||!xmrJob.ok||!xmrEngine||!xmrEngine->ready()||!safe())return;
  halt();
  auto engine=xmrEngine; auto jobCopy=xmrJob; int n=moneroThreadCount(); activeThreads=n+(dualMode()?xelisThreadCount():0);
  if(stats.totalHashes==0)miningClock.restart();
  auto g=generation; cancel=false;
  QString jobId=QString::fromStdString(jobCopy.jobId);
  for(int k=0;k<n;++k)pool.emplace_back([=,this]{
   randomx_vm* vm=engine->createVm();
   if(!vm){QMetaObject::invokeMethod(this,[this]{logLine("RandomX-VM konnte nicht erstellt werden (Speicher?). Worker gestoppt.");},Qt::QueuedConnection);return;}
   auto blob=jobCopy.blob;
   for(quint64 nonce=quint64(k);!cancel&&nonce<=(quint64(1)<<32)-1;nonce+=quint64(n)){
    kn::moneroSetNonce(blob,uint32_t(nonce));
    auto t0=std::chrono::steady_clock::now();
    unsigned char hash[32];
    kn::RandomXEngine::hash(vm,blob.data(),blob.size(),hash);
    ++hashes;
    if(kn::moneroHashMeetsTarget(hash,jobCopy.target.expanded)){
     QString nonceHex=QString::fromStdString(kn::moneroNonceHex(uint32_t(nonce)));
     QString resultHex=QString::fromStdString(kn::toHex(hash,32));
     QMetaObject::invokeMethod(this,[=,this]{submitMoneroShare(g,jobId,nonceHex,resultHex);},Qt::QueuedConnection);
    }
    int duty=dutyPercent.load();
    if(duty<100){auto spent=std::chrono::steady_clock::now()-t0;auto rest=spent*(100-duty)/std::max(1,duty);if(rest>std::chrono::milliseconds(0))std::this_thread::sleep_for(rest);}
   }
   randomx_destroy_vm(vm);
  });
  logLine(QString("Monero-Mining läuft: %1 Thread(s), %2, Job %3, Difficulty ca. %4. Shares zählen erst als akzeptiert, wenn der Pool sie bestätigt.").arg(n).arg(engine->fastMode()?"Fast-Mode":"Light-Mode",jobId).arg(jobCopy.target.difficulty,0,'f',0));
 }
 void launchMonero(){
  if(!requested||!xmrLoggedIn||!xmrJob.ok||!safe())return;
  bool wantFast=moneroFast->isChecked();
  if(xmrEngine&&xmrEngine->ready()&&xmrEngine->seedHex()==xmrJob.seedHashHex&&xmrEngineFast==wantFast){startMoneroWorkers();return;}
  if(xmrInitRunning.load())return;  // init already running, job picked up after
  halt();
  auto seedBytes=kn::fromHex(xmrJob.seedHashHex);
  if(seedBytes.size()!=32)return;
  std::array<unsigned char,32> seed{};std::memcpy(seed.data(),seedBytes.data(),32);
  int initThreads=moneroThreadCount();
  if(xmrInitThread.joinable())xmrInitThread.join();
  xmrInitRunning=true;
  status->setText(wantFast?"RandomX-Dataset wird aufgebaut (~2 GB, kann dauern) …":"RandomX-Cache wird aufgebaut …");
  logLine(status->text());
  xmrInitThread=std::thread([this,seed,wantFast,initThreads]{
   auto engine=std::make_shared<kn::RandomXEngine>();
   std::string detail;
   bool ok=engine->init(seed.data(),wantFast,initThreads,detail);
   xmrInitRunning=false;
   QMetaObject::invokeMethod(this,[this,engine,ok,detail,wantFast]{
    logLine(QString::fromStdString(detail));
    if(!ok){status->setText("RandomX-Fehler – siehe Log");return;}
    xmrEngine=engine;xmrEngineFast=wantFast;
    if(requested&&xmrLoggedIn)startMoneroWorkers();
   },Qt::QueuedConnection);
  });
 }
 void moneroReconnect(const QString& reason){
  halt();xmrLoggedIn=false;pending.clear();keepaliveTimer.stop();connectTimer.stop();
  intentionalSwitch=true;sock.abort();
  if(!requested)return;
  if(!reconnect->isChecked()){closeMining();return;}
  int delay=kn::reconnectDelayMs(attempts++);
  logLine(reason+QString(" Neuer Versuch in %1 s.").arg(delay/1000));
  status->setText(QString("Neuer Versuch in %1 s").arg(delay/1000));
  retry.start(delay);
 }
 void readMonero(){
  while(sock.bytesAvailable()>0){
   QByteArray chunk=sock.read(16384);
   if(chunk.isEmpty())break;
   auto lines=lineBuffer.feed(std::string_view(chunk.constData(),size_t(chunk.size())));
   if(lineBuffer.overflowed()){moneroReconnect("Pool-Nachricht zu lang (>64 KiB), Verbindung getrennt.");return;}
   for(const auto& rawLine:lines){
    if(rawLine.empty())continue;
    if(stratumDebugCheck->isChecked()){
     QString shown=QString::fromStdString(rawLine);
     shown.replace(moneroAddress->text().trimmed(),QString::fromStdString(kn::maskWorker(moneroAddress->text().trimmed().toStdString())));
     logLine("Monero-Stratum <- "+shown.left(400));
    }
    auto msg=kn::parseStratumLine(rawLine);
    QString excerpt=QString::fromStdString(rawLine).left(300);
    if(msg.kind==kn::StratumKind::Invalid){logLine("Pool-Nachricht verworfen ("+QString::fromStdString(msg.problem)+"): "+excerpt);continue;}
    if(!msg.method.empty()){
     if(msg.method=="job"){
      auto job=kn::parseMoneroJob(msg.params);
      if(!job.ok){logLine("Ungültiger Monero-Job verworfen: "+QString::fromStdString(job.problem));continue;}
      xmrJob=job;
      logLine(QString("Neuer Monero-Job %1 (Höhe %2, Difficulty ca. %3).").arg(QString::fromStdString(job.jobId)).arg(job.height).arg(job.target.difficulty,0,'f',0));
      launchMonero();
     }else logLine("Unbekannte Pool-Nachricht ignoriert: "+QString::fromStdString(msg.method));
     continue;
    }
    if(!xmrLoggedIn){
     if(msg.hasError){moneroReconnect("Monero-Login vom Pool abgelehnt: "+QString::fromStdString(msg.errorText)+". Adresse/Worker/Host/Port prüfen.");return;}
     auto login=kn::parseMoneroLoginResult(msg.result);
     if(!login.ok){moneroReconnect("Monero-Login-Antwort nicht verwertbar: "+QString::fromStdString(login.problem));return;}
     xmrSessionId=QString::fromStdString(login.sessionId);
     xmrJob=login.job;xmrLoggedIn=true;attempts=0;connectTimer.stop();
     status->setText("Verbunden (Monero)");
     activePoolLabel->setText(QString("Aktiver Pool: %1:%2%3 (Monero/RandomX)").arg(moneroHost->text()).arg(moneroPort->value()).arg(moneroTls->isChecked()?", TLS":""));
     logLine(QString("Monero-Login ok – mit Pool verbunden (Job %1, Difficulty ca. %2). Eingereicht ist nicht akzeptiert.").arg(QString::fromStdString(xmrJob.jobId)).arg(xmrJob.target.difficulty,0,'f',0));
     keepaliveTimer.start(30000);
     launchMonero();
     continue;
    }
    if(msg.hasId&&pending.remove(int(msg.id))){
     auto outcome=kn::classifyMoneroSubmit(msg);
     if(outcome==kn::MoneroSubmitOutcome::Accepted)++stats.accepted;
     else{++stats.rejected;logLine(msg.hasError?QString("Monero-Share vom Pool abgelehnt: %1").arg(QString::fromStdString(msg.errorText)):QString("Monero-Share-Antwort ohne OK als abgelehnt gezählt: %1").arg(excerpt));}
     logLine(QString("Shares eingereicht: %1 | vom Pool akzeptiert: %2 | abgelehnt: %3 | veraltet/verworfen: %4").arg(stats.submitted).arg(stats.accepted).arg(stats.rejected).arg(stats.stale));
    }else if(msg.hasError){
     logLine("Pool-Fehlermeldung: "+QString::fromStdString(msg.errorText));
    }
    // keepalived replies and other responses need no action.
   }
  }
 }
 void connectMonero(){
  if(!requested)return;
  if(!safe()){checkThermal();return;}
  intentionalSwitch=false;lostHandled=false;lineBuffer.reset();xmrLoggedIn=false;
  status->setText("Verbinde (Monero) …");
  logLine(QString("Verbinde zu Monero-Pool %1:%2 (%3, RandomX rx/0) …").arg(moneroHost->text()).arg(moneroPort->value()).arg(moneroTls->isChecked()?"TLS":"TCP ohne TLS"));
  connectTimer.start(15000);
  if(moneroTls->isChecked())sock.connectToHostEncrypted(moneroHost->text(),moneroPort->value());
  else sock.connectToHost(moneroHost->text(),moneroPort->value());
 }
 // Etappe 15: Xelis (XelisHash v3) + Dual-Modus. Eigener Socket,
 // eigene Worker/Zähler; Temperaturschutz und CPU-Limit gelten
 // gemeinsam für beide Coins (fail-closed über closeMining).
 void refreshXelisAddressLabel(){
  auto check=kn::checkXelisAddress(xelisAddress->text().trimmed().toStdString());
  xelisAddressLabel->setText(check.ok?"Xelis-Adresse gültig (Prüfsumme ok). Auszahlung an diese Adresse, sofern der Pool das so handhabt.":QString::fromStdString(check.problem));
  xelisAddressLabel->setWordWrap(true);
 }
 void sendXelis(const std::string& wire){
  if(sock2.state()!=QAbstractSocket::ConnectedState)return;
  if(stratumDebugCheck->isChecked()){
   QString shown=QString::fromStdString(wire);
   shown.replace(xelisAddress->text().trimmed(),QString::fromStdString(kn::maskWorker(xelisAddress->text().trimmed().toStdString())));
   logLine("Xelis-Stratum -> "+shown);
  }
  sock2.write(QByteArray::fromStdString(wire)+'\n');
 }
 void submitXelisShare(quint64 g,const QString& jobId,uint64_t nonce){
  if(g!=xelisGeneration||xelisCancel||!xelJob.ok||QString::fromStdString(xelJob.jobId)!=jobId){++xelisStats.stale;return;}
  if(!requested||!xelAuthorized||!safe()||sock2.state()!=QAbstractSocket::ConnectedState){++xelisStats.stale;logLine("Xelis-Share verworfen: Sitzung nicht aktiv/thermisch sicher.");return;}
  if(pending2.size()>=int(kn::kMaxPendingShares)){++xelisStats.stale;logLine("Xelis-Share verworfen: zu viele offene Submit-Anfragen.");return;}
  do{seq2=seq2>=2000000000?10:seq2+1;}while(pending2.contains(seq2));
  int id=seq2;pending2.insert(id);++xelisStats.submitted;
  sendXelis(kn::xelisSubmitMessage(id,xelisWorker->text().trimmed().toStdString(),jobId.toStdString(),nonce));
 }
 void startXelisWorkers(){
  if(!requested||!xelAuthorized||!xelJob.ok||!xelSub.ok||xelDifficulty<1||!safe())return;
  haltXelis();
  auto jobCopy=xelJob; auto subCopy=xelSub; uint64_t diff=xelDifficulty;
  int n=xelisThreadCount();
  if(!dualMode())activeThreads=n;
  if(xelisStats.totalHashes==0&&!dualMode())miningClock.restart();
  auto g=xelisGeneration; xelisCancel=false;
  QString jobId=QString::fromStdString(jobCopy.jobId);
  for(int k=0;k<n;++k)xelisPool.emplace_back([=,this]{
   kn::XelisScratchpad pad;
   auto work=kn::xelisMinerWork(jobCopy,subCopy.extraNonce,subCopy.publicKey,0);
   for(uint64_t nonce=uint64_t(k);!xelisCancel;nonce+=uint64_t(n)){
    kn::xelisSetNonce(work,nonce);
    auto t0=std::chrono::steady_clock::now();
    auto hash=kn::xelisHashV3(work.data(),work.size(),pad);
    ++xelisHashes;
    if(kn::xelisHashMeetsDifficulty(hash.data(),diff)){
     QMetaObject::invokeMethod(this,[=,this]{submitXelisShare(g,jobId,nonce);},Qt::QueuedConnection);
    }
    int duty=dutyPercent.load();
    if(duty<100){auto spent=std::chrono::steady_clock::now()-t0;auto rest=spent*(100-duty)/std::max(1,duty);if(rest>std::chrono::milliseconds(0))std::this_thread::sleep_for(rest);}
   }
  });
  logLine(QString("Xelis-Mining läuft: %1 Thread(s), Job %2, Pool-Difficulty %3. Shares zählen erst als akzeptiert, wenn der Pool sie bestätigt.").arg(n).arg(jobId).arg(qulonglong(diff)));
 }
 void xelisReconnect(const QString& reason){
  haltXelis();xelSubscribed=false;xelAuthorized=false;pending2.clear();connectTimerXelis.stop();
  intentionalSwitch2=true;sock2.abort();
  if(!requested)return;
  if(!reconnect->isChecked()){closeMining();return;}
  int delay=kn::reconnectDelayMs(attempts2++);
  logLine(reason+QString(" Neuer Xelis-Versuch in %1 s.").arg(delay/1000));
  if(!dualMode())status->setText(QString("Neuer Versuch in %1 s").arg(delay/1000));
  retryXelis.start(delay);
 }
 void readXelis(){
  while(sock2.bytesAvailable()>0){
   QByteArray chunk=sock2.read(16384);
   if(chunk.isEmpty())break;
   auto lines=lineBuffer2.feed(std::string_view(chunk.constData(),size_t(chunk.size())));
   if(lineBuffer2.overflowed()){xelisReconnect("Xelis-Pool-Nachricht zu lang (>64 KiB), Verbindung getrennt.");return;}
   for(const auto& rawLine:lines){
    if(rawLine.empty())continue;
    if(stratumDebugCheck->isChecked()){
     QString shown=QString::fromStdString(rawLine);
     shown.replace(xelisAddress->text().trimmed(),QString::fromStdString(kn::maskWorker(xelisAddress->text().trimmed().toStdString())));
     logLine("Xelis-Stratum <- "+shown.left(400));
    }
    auto msg=kn::parseStratumLine(rawLine);
    QString excerpt=QString::fromStdString(rawLine).left(300);
    if(msg.kind==kn::StratumKind::Invalid){logLine("Xelis-Pool-Nachricht verworfen ("+QString::fromStdString(msg.problem)+"): "+excerpt);continue;}
    if(!msg.method.empty()){
     if(msg.method=="mining.notify"){
      auto job=kn::parseXelisNotify(msg.params);
      if(!job.ok){logLine("Ungültiger Xelis-Job verworfen: "+QString::fromStdString(job.problem));continue;}
      xelJob=job;
      logLine(QString("Neuer Xelis-Job %1 (Difficulty %2).").arg(QString::fromStdString(job.jobId)).arg(qulonglong(xelDifficulty)));
      startXelisWorkers();
     }else if(msg.method=="mining.set_difficulty"){
      uint64_t d=0;
      if(kn::parseXelisDifficulty(msg.params,d)){xelDifficulty=d;logLine(QString("Xelis-Pool-Difficulty: %1").arg(qulonglong(d)));if(xelJob.ok)startXelisWorkers();}
      else logLine("Ungültige Xelis-Difficulty verworfen: "+excerpt);
     }else if(msg.method=="mining.set_extranonce"){
      if(msg.params.type==kn::StratumJson::Type::Array&&msg.params.array.size()>=1&&msg.params.array[0].type==kn::StratumJson::Type::String&&kn::validHex(msg.params.array[0].str,64)){
       auto extra=kn::fromHex(msg.params.array[0].str);
       std::memcpy(xelSub.extraNonce.data(),extra.data(),32);
       if(msg.params.array.size()>=3&&msg.params.array[2].type==kn::StratumJson::Type::String&&kn::validHex(msg.params.array[2].str,64)){
        auto pub=kn::fromHex(msg.params.array[2].str);
        std::memcpy(xelSub.publicKey.data(),pub.data(),32);
       }
       logLine("Xelis-ExtraNonce aktualisiert.");
       if(xelJob.ok)startXelisWorkers();
      }else logLine("Ungültige Xelis-ExtraNonce verworfen: "+excerpt);
     }else if(msg.method=="mining.ping"){
      sendXelis(kn::xelisPongMessage(msg.hasId?msg.id:0));
     }else if(msg.method=="mining.print"){
      logLine("Xelis-Pool-Meldung: "+excerpt);
     }else logLine("Unbekannte Xelis-Pool-Nachricht ignoriert: "+QString::fromStdString(msg.method));
     continue;
    }
    if(!xelSubscribed){
     if(msg.hasError){xelisReconnect("Xelis-Subscribe vom Pool abgelehnt: "+QString::fromStdString(msg.errorText)+". Host/Port/TLS und Algorithmus xel/v3 prüfen.");return;}
     auto sub=kn::parseXelisSubscribeResult(msg.result);
     if(!sub.ok){xelisReconnect("Xelis-Subscribe-Antwort nicht verwertbar: "+QString::fromStdString(sub.problem));return;}
     xelSub=sub;xelSubscribed=true;
     logLine("Xelis-Subscribe ok, autorisiere Worker …");
     sendXelis(kn::xelisAuthorizeMessage(2,xelisAddress->text().trimmed().toStdString(),xelisWorker->text().trimmed().toStdString()));
     continue;
    }
    if(!xelAuthorized){
     if(msg.hasError||!(msg.hasResult&&msg.result.type==kn::StratumJson::Type::Bool&&msg.result.boolean)){
      xelisReconnect("Xelis-Autorisierung abgelehnt"+(msg.hasError?QString(": ")+QString::fromStdString(msg.errorText):QString())+". Adresse/Worker prüfen.");return;
     }
     xelAuthorized=true;attempts2=0;connectTimerXelis.stop();
     status->setText(dualMode()?"Verbunden (Dual: Monero + Xelis)":"Verbunden (Xelis)");
     activePoolLabel->setText(QString("Aktiver Pool: %1:%2%3 (Xelis/XelisHash v3)%4").arg(xelisHost->text()).arg(xelisPort->value()).arg(xelisTls->isChecked()?", TLS":"",dualMode()?" + Monero-Pool":""));
     logLine("Xelis-Autorisierung ok – mit Pool verbunden. Eingereicht ist nicht akzeptiert.");
     if(xelJob.ok)startXelisWorkers();
     continue;
    }
    if(msg.hasId&&pending2.remove(int(msg.id))){
     auto outcome=kn::classifyXelisSubmit(msg);
     if(outcome==kn::XelisSubmitOutcome::Accepted)++xelisStats.accepted;
     else{++xelisStats.rejected;logLine(msg.hasError?QString("Xelis-Share vom Pool abgelehnt: %1").arg(QString::fromStdString(msg.errorText)):QString("Xelis-Share-Antwort ohne OK als abgelehnt gezählt: %1").arg(excerpt));}
     logLine(QString("Xelis-Shares eingereicht: %1 | vom Pool akzeptiert: %2 | abgelehnt: %3 | veraltet/verworfen: %4").arg(xelisStats.submitted).arg(xelisStats.accepted).arg(xelisStats.rejected).arg(xelisStats.stale));
    }else if(msg.hasError){
     logLine("Xelis-Pool-Fehlermeldung: "+QString::fromStdString(msg.errorText));
    }
   }
  }
 }
 void connectXelis(){
  if(!requested)return;
  if(!safe()){checkThermal();return;}
  intentionalSwitch2=false;lostHandled2=false;lineBuffer2.reset();xelSubscribed=false;xelAuthorized=false;
  if(!dualMode())status->setText("Verbinde (Xelis) …");
  logLine(QString("Verbinde zu Xelis-Pool %1:%2 (%3, XelisHash v3) …").arg(xelisHost->text()).arg(xelisPort->value()).arg(xelisTls->isChecked()?"TLS":"TCP ohne TLS"));
  connectTimerXelis.start(15000);
  if(xelisTls->isChecked())sock2.connectToHostEncrypted(xelisHost->text(),xelisPort->value());
  else sock2.connectToHost(xelisHost->text(),xelisPort->value());
 }
 void lostXelis(){
  if(intentionalSwitch2){intentionalSwitch2=false;return;}
  if(lostHandled2)return;lostHandled2=true;
  if(xelisMode()&&requested){xelisReconnect("Verbindung zum Xelis-Pool verloren.");return;}
 }
 void runXelisBenchmark(){
  if(benchmarkThread.joinable())benchmarkThread.join();
  benchmarkRunning=true;benchmarkButton->setEnabled(false);start->setEnabled(false);
  benchmarkLabel->setText("XelisHash-Benchmark + Selbsttest läuft (lokal, kein Mining, kein Pool)…");
  int selected=threads->value();
  benchmarkThread=std::thread([this,selected]{
   kn::XelisScratchpad pad;
   unsigned char zero[112]={};
   auto h=kn::xelisHashV3(zero,112,pad);
   bool selfOk=kn::toHex(h.data(),32)=="69ac67285efd5ca22afc05c4ecee5bda169de4e9ef08fa39d4a6798494cd67a3";
   std::atomic<quint64> counted{0};
   auto t0=std::chrono::steady_clock::now();
   auto deadline=t0+std::chrono::seconds(2);
   std::vector<std::thread> workers;
   for(int k=0;k<selected;++k)workers.emplace_back([&,k]{
    kn::XelisScratchpad p;
    unsigned char input[112]={};
    for(uint64_t nonce=uint64_t(k);std::chrono::steady_clock::now()<deadline;nonce+=uint64_t(selected)){
     for(int i=0;i<8;++i)input[40+i]=static_cast<unsigned char>(nonce>>(56-8*i));
     kn::xelisHashV3(input,112,p);
     ++counted;
    }
   });
   for(auto&w:workers)w.join();
   double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
   double hps=secs>0?double(counted.load())/secs:0;
   QMetaObject::invokeMethod(this,[this,selfOk,hps,selected]{
    benchmarkRunning=false;benchmarkButton->setEnabled(true);start->setEnabled(true);
    if(selfOk&&hps>0){xelisBenchmarkHps=hps;QString text=QString("XelisHash-Benchmark (%1 Threads): %2 H/s auf diesem Rechner, Selbsttest gegen offiziellen Testvektor bestanden (lokal gemessen, kein Mining, keine Ertragszusage)").arg(selected).arg(hps,0,'f',1);benchmarkLabel->setText(text);logLine(text);}
    else benchmarkLabel->setText("XelisHash-Selbsttest fehlgeschlagen – siehe Log.");
   },Qt::QueuedConnection);
  });
 }
 void connectPool(){if(dualMode()){connectMonero();connectXelis();return;}if(coinBox->currentIndex()==2){connectXelis();return;}if(moneroMode()){connectMonero();return;}if(!requested)return;if(!safe()){checkThermal();return;}intentionalSwitch=false;lostHandled=false;lineBuffer.reset();difficulty=1;if(failover.current())applyPool(*failover.current());status->setText("Verbinde...");logLine(QString("Verbinde zu Pool %1:%2 (%3, Stratum V1) …").arg(host->text()).arg(port->value()).arg(tls->isChecked()?"TLS":"TCP ohne TLS"));connectTimer.start(15000);if(tls->isChecked())sock.connectToHostEncrypted(host->text(),port->value());else sock.connectToHost(host->text(),port->value());}
 void lost(){if(intentionalSwitch){intentionalSwitch=false;return;}if(lostHandled)return;lostHandled=true;if(moneroMode()&&requested){moneroReconnect("Verbindung zum Monero-Pool verloren.");return;}if(requested)failoverToNext(kn::PoolFailure::Disconnected);else{halt();session.reset();pending.clear();start->setEnabled(true);status->setText("Offline");}}

 // Etappe 9: Wallet-/Worker-Pruefung in der GUI. Private Schluessel und
 // ungueltige (walletfoermige) Adressen blockieren den Start; ein reines
 // Pool-Konto (account.worker) ist erlaubt, wird aber klar markiert.
 void refreshMoneroAddressLabel(){
  auto check=kn::checkMoneroAddress(moneroAddress->text().trimmed().toStdString());
  if(check.kind==kn::MoneroAddressKind::Standard)moneroAddressLabel->setText("Monero-Adresse gültig (Prüfsumme ok). Auszahlung an diese Adresse, sofern der Pool das so handhabt.");
  else if(check.kind==kn::MoneroAddressKind::Subaddress)moneroAddressLabel->setText("Monero-Subaddress gültig (Prüfsumme ok).");
  else moneroAddressLabel->setText(QString::fromStdString(check.problem));
  moneroAddressLabel->setWordWrap(true);
 }
 void refreshWalletLabel(){
  if(moneroMode()||xelisMode()){refreshMoneroAddressLabel();refreshXelisAddressLabel();walletLabel->setText(dualMode()?"Dual-Modus (Monero + Xelis): Bitcoin-Wallet-Feld wird nicht verwendet. Aufteilung bringt keinen Mehrertrag – jeder Coin läuft langsamer als allein.":xelisMode()?"Xelis-Modus: Bitcoin-Wallet-Feld wird nicht verwendet.":"Monero-Modus: Bitcoin-Wallet-Feld wird nicht verwendet.");walletLabel->setWordWrap(true);return;}
  auto kind=kn::classifyWorker(worker->text().toStdString());
  QString text;
  switch(kind){
   case kn::WorkerKind::Wallet: text="Wallet-Adresse gültig (Prüfsumme ok). Auszahlung an diese Adresse, sofern der Pool das so handhabt."; break;
   case kn::WorkerKind::Account: text="Hinweis: Das ist keine Wallet-Adresse, sondern ein Pool-Konto/Worker. Auszahlung dann über das Pool-Konto – bitte prüfen, ob der Pool das so erwartet."; break;
   case kn::WorkerKind::PrivateKey: text="STOPP: Das sieht nach einem privaten Schlüssel oder einer Seed-Phrase aus. Niemals eingeben oder speichern – nur die öffentliche Adresse (1…, 3…, bc1q… oder bc1p…). Start ist blockiert."; break;
   case kn::WorkerKind::InvalidWallet: text="Warnung: Wallet-Adresse ungültig (Prüfsumme/Format) oder Worker fehlt. Bitte öffentliche Adresse aus der Wallet kopieren. Start ist blockiert."; break;
  }
  walletLabel->setText(text); walletLabel->setWordWrap(true);
 }
 bool walletStartAllowed(){
  auto kind=kn::classifyWorker(worker->text().toStdString());
  if(kind==kn::WorkerKind::Wallet) return true;
  if(kind==kn::WorkerKind::Account){
   return QMessageBox::question(this,"Pool-Konto statt Wallet?",
    "Der Worker ist keine Wallet-Adresse, sondern ein Pool-Konto/Worker.\n\n"
    "Nur fortfahren, wenn der Pool Auszahlungen über dieses Konto abwickelt. Fortfahren?",
    QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes;
  }
  QMessageBox::warning(this,"Wallet-Adresse prüfen",walletLabel->text());
  return false;
 }
 // Gefuehrte Ersteinrichtung (deutsch). Mining startet dadurch NICHT:
 // danach ist immer noch der ausdrueckliche Start-Klick noetig.
 void runSetupDialog(){
  QDialog dialog(this); dialog.setWindowTitle("Ersteinrichtung – KN Bitcoin Miner");
  auto *layout=new QVBoxLayout(&dialog);
  auto *intro=new QLabel("Willkommen! Trage Pool und deine öffentliche Bitcoin-Adresse ein.\n"
   "• Nur die öffentliche Adresse (1…, 3…, bc1q… oder bc1p…) – niemals Seed-Phrase oder privaten Schlüssel.\n"
   "• Mining startet nie automatisch, sondern nur über den Start-Button mit Bestätigung.\n"
   "• Ehrlich: CPU/GPU-Mining ist gegenüber ASICs wirtschaftlich weit unterlegen und kostet Strom. Keine Gewinnzusage.");
  intro->setWordWrap(true); layout->addWidget(intro);
  auto *form=new QFormLayout;
  QLineEdit hostEdit(host->text()), walletEdit, workerEdit;
  QSpinBox portEdit; portEdit.setRange(1,65535); portEdit.setValue(port->value());
  QCheckBox tlsEdit("TLS (verschlüsselte Pool-Verbindung)"); tlsEdit.setChecked(tls->isChecked());
  QString currentWorker=worker->text(); int dot=currentWorker.indexOf('.');
  if(kn::classifyWorker(currentWorker.toStdString())==kn::WorkerKind::Wallet){
   walletEdit.setText(dot>=0?currentWorker.left(dot):currentWorker);
   if(dot>=0) workerEdit.setText(currentWorker.mid(dot+1));
  }
  form->addRow("Pool-Host", &hostEdit);
  form->addRow("Port", &portEdit);
  form->addRow(&tlsEdit);
  form->addRow("Öffentliche Bitcoin-Adresse (Wallet)", &walletEdit);
  form->addRow("Workername (optional)", &workerEdit);
  layout->addLayout(form);
  auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText("Übernehmen (Mining startet noch nicht)");
  buttons->button(QDialogButtonBox::Cancel)->setText("Abbrechen");
  layout->addWidget(buttons);
  connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
  connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
  while(dialog.exec()==QDialog::Accepted){
   kn::SetupInput in{hostEdit.text().toStdString(),portEdit.value(),tlsEdit.isChecked(),
                     walletEdit.text().toStdString(),workerEdit.text().toStdString()};
   auto problems=kn::validateSetup(in);
   if(!problems.empty()){
    QStringList lines; for(auto&problem:problems) lines<<QString::fromStdString(problem);
    QMessageBox::warning(this,"Einrichtung noch nicht vollständig",lines.join("\n\n"));
    continue;
   }
   host->setText(hostEdit.text().trimmed()); port->setValue(portEdit.value());
   tls->setChecked(tlsEdit.isChecked());
   worker->setText(QString::fromStdString(kn::composeWorker(in.wallet,in.workerName)));
   refreshWalletLabel(); saveSettings();
   QMessageBox::information(this,"Einrichtung gespeichert",
    "Pool und Wallet sind gespeichert. Mining läuft noch nicht.\n\n"
    "Starte es nur bewusst über „Mining starten“ und prüfe vorher Stromkosten und Temperaturgrenzen. "
    "CPU/GPU-Mining ist gegenüber ASICs wirtschaftlich weit unterlegen; es gibt keine Gewinnzusage.");
   logLine("Ersteinrichtung abgeschlossen (Mining nicht gestartet).");
   return;
  }
 }
 kn::GpuDecision currentGpuDecision(){
  bool fresh=gpuSampleAge.isValid()&&gpuSampleAge.elapsed()<=12000;
  return kn::gpuDecision(gpuCheck->isChecked(),gpuSelected>=0,gpuSelfTestPassed,
                         gpuTemperature,gpuTempLimit->value(),fresh);
 }
 void pollGpuSensor(){
  if(gpuSensor.state()!=QProcess::NotRunning) return;
#ifdef Q_OS_WIN
  gpuSensor.start("powershell.exe",{"-NoProfile","-NonInteractive","-Command","$ErrorActionPreference='Stop'; $s=Get-CimInstance -Namespace root/LibreHardwareMonitor -ClassName Sensor | Where-Object { $_.SensorType -eq 'Temperature' -and $_.Identifier -match 'gpu|radeon' }; if($s){($s | Measure-Object Value -Maximum).Maximum.ToString([Globalization.CultureInfo]::InvariantCulture)}"});
#endif
 }
 // Gemeinsamer Submit-Pfad für CPU- und GPU-Shares: gleiche Guards
 // (Generation/Job aktuell, autorisiert, thermisch sicher, verbunden,
 // Pending-Limit); GPU-Shares zusaetzlich nur bei GpuDecision::Allowed
 // (explizit aktiviert + Selbsttest bestanden + frische Temperatur).
 void submitShare(quint64 g,const QJsonArray&j,const QString&extraHex,const QString&ns,bool fromGpu){
  if(g!=generation||cancel||job.size()<9||job[0]!=j[0]){++stats.stale;return;}
  if(fromGpu&&!kn::gpuSubmitAllowed(currentGpuDecision(),session.authorized(),
      sock.state()==QAbstractSocket::ConnectedState,true,
      int(pending.size()),int(kn::kMaxPendingShares))){
   ++stats.stale; logLine("GPU-Share verworfen: GPU-Freigabe/Sitzung nicht aktiv (Selbsttest, Temperatur, Autorisierung)."); return;
  }
  if(!requested||!session.authorized()||!safe()||sock.state()!=QAbstractSocket::ConnectedState){
   ++stats.stale; logLine("Share verworfen: Sitzung nicht aktiv/autorisiert/thermisch sicher."); return;
  }
  if(pending.size()>=int(kn::kMaxPendingShares)){++stats.stale;logLine("Share verworfen: zu viele offene Submit-Anfragen.");return;}
  do{seq=seq>=2000000000?10:seq+1;}while(pending.contains(seq));
  int id=seq; pending.insert(id); ++stats.submitted;
  send("mining.submit",{worker->text(),j[0],extraHex,j[7],ns},id);
 }
 // GPU-Worker: laeuft nur bei GpuDecision::Allowed. Eigener
 // ExtraNonce2-Bereich (oberes Bit), damit CPU/GPU keine Arbeit doppelt
 // machen. Kernel wird je Batch neu kompiliert (OpenCL-Runtime ohne
 // Cache) – ehrlich langsam, aber korrekt; CPU bleibt Fallback.
 void launchGpu(const kn::JobFields&fields,const QJsonArray&j,
                const std::vector<unsigned char>&e1,int size,quint64 g,
                const QByteArray&target){
  if(currentGpuDecision()!=kn::GpuDecision::Allowed) return;
  if(size<2){logLine("GPU-Mining aus: ExtraNonce2 zu klein für getrennten GPU-Arbeitsbereich.");return;}
  std::array<unsigned char,32> targetBytes{};
  std::memcpy(targetBytes.data(),target.constData(),32);
  int index=gpuSelected; int load=gpuLoad->value();
  gpuCancel=false;
  gpuThread=std::thread([=,this]{
   const quint64 counterBase=(size>=8)?(quint64(1)<<63):(quint64(1)<<(size*8-1));
   for(quint64 batch=0;!cancel&&!gpuCancel;++batch){
    if(gpuDecisionSnapshot.load()!=static_cast<int>(kn::GpuDecision::Allowed)) break;
    std::vector<unsigned char> extra;
    if(!kn::encodeExtraNonce2(counterBase+batch,size,extra)) break;
    std::array<unsigned char,76> header{};
    if(!kn::buildHeaderPrefix(fields,e1,extra,header)) break;
    auto extraHex=QString::fromStdString(kn::toHex(extra.data(),extra.size()));
    std::vector<uint32_t> found; std::string detail;
    auto batchStart=std::chrono::steady_clock::now();
    constexpr uint32_t count=uint32_t(1)<<24;
    bool ok=gpuRuntime.scanBatch(index,header.data(),targetBytes.data(),0,count,64,found,detail);
    if(!ok){
     QMetaObject::invokeMethod(this,[this,detail]{gpuSelfTestPassed=false;logLine("GPU-Mining gestoppt: "+QString::fromStdString(detail)+" (CPU-Fallback)");refreshGpuStatus();},Qt::QueuedConnection);
     break;
    }
    hashes+=count;
    for(uint32_t nonce:found){
     auto ns=QString("%1").arg(nonce,8,16,QChar('0'));
     QMetaObject::invokeMethod(this,[=,this]{submitShare(g,j,extraHex,ns,true);},Qt::QueuedConnection);
    }
    if(load<100){
     auto spent=std::chrono::steady_clock::now()-batchStart;
     auto rest=spent*(100-load)/std::max(1,load);
     if(rest>std::chrono::milliseconds(0)) std::this_thread::sleep_for(rest);
    }
   }
  });
  logLine("GPU-Mining aktiv (Selbsttest bestanden, frische GPU-Temperatur, explizit aktiviert).");
 }
 void launch(){if(!safe()||!session.authorized()||enSize<1||enSize>32||job.size()<9)return;halt(); if(!std::isfinite(difficulty)||difficulty<=0)return; QByteArray target(32,0); if(!shareTarget(difficulty,reinterpret_cast<unsigned char*>(target.data())))return;
 kn::JobFields fields; fields.jobId=job[0].toString().toStdString(); fields.prevHashHex=job[1].toString().toStdString(); fields.coinb1Hex=job[2].toString().toStdString(); fields.coinb2Hex=job[3].toString().toStdString(); for(auto b:job[4].toArray())fields.merkleBranchHex.push_back(b.toString().toStdString()); fields.versionHex=job[5].toString().toStdString(); fields.bitsHex=job[6].toString().toStdString(); fields.ntimeHex=job[7].toString().toStdString(); if(!kn::validJobFields(fields))return;
 auto j=job; std::vector<unsigned char> e1(en1.begin(),en1.end()); int size=enSize,n=threads->value();activeThreads=n;if(stats.totalHashes==0)miningClock.restart();auto g=generation;cancel=false;for(int k=0;k<n;++k)pool.emplace_back([=,this]{for(quint64 counter=static_cast<quint64>(k);!cancel;counter+=static_cast<quint64>(n)){std::vector<unsigned char> extra; if(!kn::encodeExtraNonce2(counter,size,extra))break; std::array<unsigned char,76> header{}; if(!kn::buildHeaderPrefix(fields,e1,extra,header))break; auto extraHex=QString::fromStdString(kn::toHex(extra.data(),extra.size())); for(quint64 nonce=0;nonce<(quint64(1)<<32)&&!cancel;nonce+=8192){uint32_t out[8192];uint32_t scanned=0;auto batchStart=std::chrono::steady_clock::now();auto found=scan_counted(header.data(),reinterpret_cast<const unsigned char*>(target.data()),uint32_t(nonce),8192,out,8192,&scanned);hashes+=scanned;{int duty=dutyPercent.load();if(duty<100){auto spent=std::chrono::steady_clock::now()-batchStart;auto rest=spent*(100-duty)/std::max(1,duty);if(rest>std::chrono::milliseconds(0))std::this_thread::sleep_for(rest);}}for(uint32_t i=0;i<found&&i<8192;++i){auto ns=QString("%1").arg(out[i],8,16,QChar('0'));QMetaObject::invokeMethod(this,[=,this]{submitShare(g,j,extraHex,ns,false);},Qt::QueuedConnection);}}}});launchGpu(fields,j,e1,size,g,target);}
 static bool validJob(const QJsonArray&p){if(p.size()<9||!p[0].isString()||!p[4].isArray()||!p[8].isBool())return false;kn::JobFields f;f.jobId=p[0].toString().toStdString();f.prevHashHex=p[1].toString().toStdString();f.coinb1Hex=p[2].toString().toStdString();f.coinb2Hex=p[3].toString().toStdString();for(auto b:p[4].toArray()){if(!b.isString())return false;f.merkleBranchHex.push_back(b.toString().toStdString());}f.versionHex=p[5].toString().toStdString();f.bitsHex=p[6].toString().toStdString();f.ntimeHex=p[7].toString().toStdString();return kn::validJobFields(f);}
 void read(){
  // Etappe 12: robuster Stratum-Empfang. LineBuffer trennt Zeilen
  // (fragmentiert, mehrere Nachrichten pro Paket, CRLF, max. 64 KiB),
  // stratum_logic.h ordnet per Request-ID zu und toleriert die
  // Antwortformen echter Pools (String-IDs, error:false, asynchrone
  // Benachrichtigungen vor der Subscribe-Antwort, Server-Requests).
  while(sock.bytesAvailable()>0){
   QByteArray chunk=sock.read(16384);
   if(chunk.isEmpty())break;
   auto lines=lineBuffer.feed(std::string_view(chunk.constData(),size_t(chunk.size())));
   if(lineBuffer.overflowed()){logLine("Pool-Nachricht zu lang (>64 KiB): Verbindung wird getrennt.");failoverToNext(kn::PoolFailure::Disconnected);return;}
   for(const auto& rawLine:lines){
    if(rawLine.empty())continue;
    if(stratumDebugCheck->isChecked())
     logLine("Stratum <- "+QString::fromStdString(kn::redactSecret(rawLine,pass->text().toStdString())));
    auto msg=kn::parseStratumLine(rawLine);
    QString excerpt=QString::fromStdString(kn::redactSecret(rawLine,pass->text().toStdString())).left(300);
    if(msg.kind==kn::StratumKind::Invalid){
     logLine(QString("Pool-Nachricht verworfen (%1): %2").arg(QString::fromStdString(msg.problem),excerpt));
     continue;
    }
    if(msg.kind==kn::StratumKind::Notification||msg.kind==kn::StratumKind::ServerRequest){
     const QString method=QString::fromStdString(msg.method);
     if(method=="mining.set_difficulty"){
      double d=0;
      if(!kn::parseDifficultyParams(msg,d)||!kn::validDifficulty(d)){logLine("Ungültige Difficulty vom Pool ignoriert: "+excerpt);continue;}
      difficulty=d;logLine(QString("Pool-Difficulty: %1").arg(d,0,'g',10));launch();
     }else if(method=="mining.notify"){
      QJsonArray p=toQtJson(msg.params).toArray();
      if(!validJob(p)){logLine("Ungültige mining.notify-Nachricht verworfen: "+excerpt);continue;}
      job=p;launch();
     }else if(method=="mining.set_extranonce"){
      kn::SubscribeInfo info;
      if(kn::parseSetExtranonceParams(msg,info)){
       en1=QByteArray::fromHex(QByteArray::fromStdString(info.extranonce1Hex));
       enSize=info.extranonce2Size;
       logLine(QString("Pool hat ExtraNonce geändert (Größe %1), Arbeit wird neu aufgebaut.").arg(enSize));
       if(session.authorized())launch();
      }else logLine("Ungültige mining.set_extranonce-Nachricht verworfen: "+excerpt);
     }else if(method=="client.show_message"){
      QString text=msg.hasParams&&msg.params.type==kn::StratumJson::Type::Array&&!msg.params.array.empty()&&msg.params.array[0].type==kn::StratumJson::Type::String?QString::fromStdString(msg.params.array[0].str):excerpt;
      logLine("Pool-Nachricht: "+text.left(300));
      if(msg.kind==kn::StratumKind::ServerRequest)sendResponse(msg,true);
     }else if(method=="client.get_version"){
      if(msg.kind==kn::StratumKind::ServerRequest)sendResponse(msg,QString("KNMiner/1.0.1"));
     }else if(method=="client.reconnect"){
      // Kein Folgen auf fremde Hosts (Redirect-Schutz): nur neu zum
      // konfigurierten Pool verbinden.
      logLine("Pool bittet um Reconnect – verbinde neu zum konfigurierten Pool (fremde Ziele werden nicht übernommen).");
      failoverToNext(kn::PoolFailure::Disconnected);return;
     }else if(method=="mining.extranonce.subscribe"||method=="mining.configure"||method=="version.rolling"){
      logLine("Pool-Erweiterung ignoriert (nicht nötig für Stratum V1): "+method);
      if(msg.kind==kn::StratumKind::ServerRequest)sendResponse(msg,QJsonObject{{"version-rolling",false}});
     }else{
      logLine("Unbekannte Pool-Nachricht ignoriert: "+method);
      if(msg.kind==kn::StratumKind::ServerRequest)
       sendResponse(msg,QJsonArray{20,QString("Not supported"),QJsonValue::Null},true);
     }
     continue;
    }
    // Antwort auf eine unserer Anfragen. In den Wartephasen ist die
    // einzige erwartete Antwort Subscribe bzw. Authorize – auch dann
    // akzeptieren, wenn der Pool eine andere/null ID zurückgibt.
    if(session.phase()==kn::SessionPhase::AwaitingSubscribe){
     if(msg.hasError){
      ++subscribeFailures;
      logLine(QString("Subscribe vom Pool abgelehnt: %1. Host/Port/TLS und Stratum V1 prüfen (kein Stratum V2).").arg(QString::fromStdString(msg.errorText)));
      session.onSubscribeResult(false);
      failoverToNext(kn::PoolFailure::AuthorizeError);return;
     }
     auto info=kn::parseSubscribeResult(msg.result);
     if(!info.ok){
      ++subscribeFailures;
      logLine(QString("Subscribe-Antwort nicht verwertbar: %1. Empfangen (gekürzt): %2").arg(QString::fromStdString(info.problem),excerpt));
      session.onSubscribeResult(false);
      failoverToNext(kn::PoolFailure::AuthorizeError);return;
     }
     subscribeFailures=0;
     session.onSubscribeResult(true);
     en1=QByteArray::fromHex(QByteArray::fromStdString(info.extranonce1Hex));
     enSize=info.extranonce2Size;
     logLine(QString("Subscribe ok (ExtraNonce1 %1, ExtraNonce2-Größe %2), sende Autorisierung …").arg(QString::fromStdString(info.extranonce1Hex.empty()?"(leer)":info.extranonce1Hex)).arg(enSize));
     send("mining.authorize",{worker->text(),pass->text()},2);
    }else if(session.phase()==kn::SessionPhase::AwaitingAuthorize){
     if(!kn::authorizeSucceeded(msg)){
      logLine(msg.hasError?QString("Autorisierung vom Pool abgelehnt: %1. Worker/Wallet und Passwort prüfen.").arg(QString::fromStdString(msg.errorText))
                          :QString("Autorisierung nicht bestätigt. Empfangen (gekürzt): %1").arg(excerpt));
      session.onAuthorizeResult(false);
      failoverToNext(kn::PoolFailure::AuthorizeError);return;
     }
     session.onAuthorizeResult(true);
     attempts=0;connectTimer.stop();
     failover.onSuccess(QDateTime::currentMSecsSinceEpoch());
     status->setText("Verbunden");
     logLine("Autorisierung ok – mit Pool verbunden. Shares zählen erst als akzeptiert, wenn der Pool sie bestätigt.");
     if(!failover.onPrimary()&&failoverReturn->value()>0)returnTimer.start(failoverReturn->value()*60000);
     launch();
    }else if(msg.hasId&&pending.remove(int(msg.id))){
     bool resultBool=msg.hasResult&&msg.result.type==kn::StratumJson::Type::Bool;
     auto outcome=kn::classifySubmit(msg.hasError,resultBool,resultBool&&msg.result.boolean);
     if(outcome==kn::SubmitOutcome::Accepted)++stats.accepted;
     else{++stats.rejected;
      if(msg.hasError)logLine(QString("Share vom Pool abgelehnt: %1").arg(QString::fromStdString(msg.errorText)));
      else if(outcome==kn::SubmitOutcome::ProtocolError)logLine("Share-Antwort ohne gültiges Ergebnis als abgelehnt gezählt: "+excerpt);}
     logLine(QString("Shares eingereicht: %1 | vom Pool akzeptiert: %2 | abgelehnt: %3 | veraltet/verworfen: %4").arg(stats.submitted).arg(stats.accepted).arg(stats.rejected).arg(stats.stale));
    }else{
     logLine(QString("Unerwartete Pool-Antwort ignoriert (ID %1): %2").arg(msg.hasId?QString::number(msg.id):QString("keine"),excerpt));
    }
   }
  }
 }
 QString statsPath(){auto dir=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(dir);return dir+"/statistics.txt";}
 void loadLifetime(){QFile f(statsPath());if(f.open(QIODevice::ReadOnly|QIODevice::Text)&&f.size()<=262144)lifetime=kn::parseLifetimeStats(QString::fromUtf8(f.readAll()).toStdString());refreshLifetimeLabel();}
 void saveLifetime(){QFile f(statsPath());if(f.open(QIODevice::WriteOnly|QIODevice::Text))f.write(QByteArray::fromStdString(kn::serializeLifetimeStats(lifetime)));}
 void accumulateLifetime(){stats.totalHashes+=hashes.exchange(0);quint64 runtime=miningClock.isValid()?quint64(miningClock.elapsed()/1000):0;kn::accumulateSession(lifetime,stats.accepted,stats.rejected,stats.stale,stats.totalHashes,runtime,sessionSnapshot);refreshLifetimeLabel();}
 void refreshLifetimeLabel(){lifetimeLabel->setText(QString("Statistik gesamt: akzeptiert %1 | abgelehnt %2 | veraltet %3 | Hashes %4 | Laufzeit %5 s | Sitzungen %6 | Benchmark-Bestwert %7 MH/s (%8 Threads)").arg(qulonglong(lifetime.accepted)).arg(qulonglong(lifetime.rejected)).arg(qulonglong(lifetime.stale)).arg(qulonglong(lifetime.totalHashes)).arg(qulonglong(lifetime.runtimeSec)).arg(qulonglong(lifetime.sessions)).arg(lifetime.benchmarkBestMhPerSec,0,'f',4).arg(lifetime.benchmarkBestThreads));lifetimeLabel->setWordWrap(true);}
 void refreshFinance(double currentMhps){if(moneroMode()||xelisMode()){double day=kn::electricityCostPerDayEur(watts->value(),price->value());financeLabel->setText(QString("Stromkosten (aus deinen Angaben): %1 EUR/Tag, %2 EUR/Monat. Ertrag wird nicht geschätzt: Er hängt von Pool-Difficulty, Gebühren, Kurs und Auszahlungsgrenze ab – keine Gewinnzusage. CPU-Mining lohnt sich meist nur, wenn der Rechner ohnehin läuft. Xelis hat einen dünnen Markt, der Kurs kann schnell fallen.").arg(day,0,'f',2).arg(kn::electricityCostPerMonthEur(watts->value(),price->value()),0,'f',2));financeLabel->setWordWrap(true);return;}double day=kn::electricityCostPerDayEur(watts->value(),price->value());double month=kn::electricityCostPerMonthEur(watts->value(),price->value());QString text=QString("Stromkosten (aus deinen Angaben Leistung × Preis): %1 EUR/Tag, %2 EUR/Monat (Monat = 365,25/12 Tage). ").arg(day,0,'f',2).arg(month,0,'f',2);double basis=currentMhps>0?currentMhps:benchmarkMhps;auto est=kn::theoreticalYield(basis,difficultyInput->value(),rewardInput->value(),btcPriceInput->value(),day);if(!est.valid)text+="Theoretische Ertragsschätzung: nicht möglich – Netzwerk-Difficulty eintragen (0 = unbekannt) und Hashrate/Benchmark nötig. Ohne diese Werte wird nichts geschätzt.";else{text+=QString("Theoretische Schätzung (keine Zusage, vor Poolgebühren/Glück/Kursschwankungen): ca. %1 BTC/Tag, %2 BTC/Monat bei %3 MH/s, Difficulty %4 und %5 BTC Blockbelohnung.").arg(est.btcPerDay,0,'g',6).arg(est.btcPerMonth,0,'g',6).arg(basis,0,'f',4).arg(difficultyInput->value(),0,'g',6).arg(rewardInput->value(),0,'f',6);if(est.eurPerDayGross>=0)text+=QString(" Brutto ca. %1 EUR/Tag, nach Stromkosten ca. %2 EUR/Tag (nur Schätzung, kein Gewinnversprechen).").arg(est.eurPerDayGross,0,'f',4).arg(est.eurPerDayNet,0,'f',4);else text+=" Für eine EUR-Schätzung zusätzlich den BTC-Preis eintragen (0 = unbekannt).";}financeLabel->setText(text);financeLabel->setWordWrap(true);}
 void refreshGpuStatus(){auto decision=currentGpuDecision();gpuDecisionSnapshot=static_cast<int>(decision);if(decision!=kn::GpuDecision::Allowed)gpuCancel=true;gpuStatusLabel->setText(QString("GPU-Status: %1%2. GPU-Shares laufen nur nach bestandenem Selbsttest, mit frischem Temperaturwert und expliziter Aktivierung über dieselben Submit-Guards wie die CPU; sonst bleibt die GPU aus und die CPU ist der Fallback. Auf echter GPU-Hardware noch ungetestet.").arg(QString::fromUtf8(kn::gpuDecisionText(decision))).arg(gpuTemperature>=0?QString(" (GPU: %1 °C%2)").arg(fmtTemp(gpuTemperature),gpuSensorName.isEmpty()?QString():QString(", Sensor: %1").arg(gpuSensorName)):QString()));gpuStatusLabel->setWordWrap(true);}
 void refreshGpu(){auto enumeration=gpuRuntime.enumerate();gpuDevices=enumeration.devices;gpuSelected=kn::selectGpuDevice(gpuDevices);if(gpuDevices.empty())gpuLabel->setText(QString("GPU: keine OpenCL-GPU erkannt%1 – CPU-Fallback aktiv.").arg(enumeration.error.empty()?QString():QString(" (%1)").arg(QString::fromStdString(enumeration.error))));else{QStringList parts;for(auto&d:gpuDevices)parts<<QString::fromStdString(kn::gpuSummary(d));gpuLabel->setText("GPU(s): "+parts.join(" | "));}gpuLabel->setWordWrap(true);gpuSelfTestButton->setEnabled(gpuSelected>=0);refreshGpuStatus();}
 void runGpuSelfTest(){if(gpuSelected<0)return;gpuSelfTestButton->setEnabled(false);gpuStatusLabel->setText("GPU-Selbsttest läuft (Kernel wird auf der GPU kompiliert und gegen die Referenz geprüft, kein Mining) …");int index=gpuSelected;if(gpuSelfTestThread.joinable())gpuSelfTestThread.join();gpuSelfTestThread=std::thread([this,index]{std::string detail;bool ok=gpuRuntime.selfTest(index,detail);QMetaObject::invokeMethod(this,[this,ok,detail]{gpuSelfTestPassed=ok;gpuSelfTestButton->setEnabled(gpuSelected>=0);logLine(QString::fromStdString(detail));refreshGpuStatus();},Qt::QueuedConnection);});}
 void exportStats(bool json){if(requested)accumulateLifetime();QString path=QFileDialog::getSaveFileName(this,json?"Statistik als JSON exportieren":"Statistik als CSV exportieren",json?"knminer-statistik.json":"knminer-statistik.csv",json?"JSON (*.json)":"CSV (*.csv)");if(path.isEmpty())return;QFile f(path);if(f.open(QIODevice::WriteOnly|QIODevice::Text)){f.write(QByteArray::fromStdString(json?kn::exportLifetimeJson(lifetime):kn::exportLifetimeCsv(lifetime)));logLine("Statistik exportiert: "+path);}else logLine("Statistik-Export fehlgeschlagen: "+path);}
 void runBenchmark(){if(requested||benchmarkRunning)return;if(xelisMode()&&!dualMode()){runXelisBenchmark();return;}if(moneroMode()){runMoneroBenchmark();return;}if(benchmarkThread.joinable())benchmarkThread.join();benchmarkRunning=true;benchmarkButton->setEnabled(false);start->setEnabled(false);benchmarkLabel->setText("Benchmark läuft (lokal, kein Mining, kein Pool)…");int selected=threads->value();benchmarkThread=std::thread([this,selected]{std::vector<kn::BenchmarkResult> results;std::vector<int> configs={1};if(selected>1)configs.push_back(selected);for(int n:configs){std::atomic<quint64> counted{0};auto t0=std::chrono::steady_clock::now();auto deadline=t0+std::chrono::seconds(2);std::vector<std::thread> workers;for(int k=0;k<n;++k)workers.emplace_back([&]{unsigned char header[80]={};unsigned char target[32]={};for(int i=0;i<76;++i)header[i]=static_cast<unsigned char>(i*37+11);uint32_t out[16];uint32_t nonce=uint32_t(k)*1000000u;while(std::chrono::steady_clock::now()<deadline){uint32_t scanned=0;scan_counted(header,target,nonce,8192,out,16,&scanned);counted+=scanned;nonce+=8192;}});for(auto&w:workers)w.join();double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();results.push_back({n,counted.load(),secs});}QMetaObject::invokeMethod(this,[this,results]{benchmarkRunning=false;benchmarkButton->setEnabled(true);start->setEnabled(true);QStringList parts;for(auto&r:results)parts<<QString("%1 Thread(s): %2 MH/s").arg(r.threads).arg(r.mhPerSec(),0,'f',4);QString text="Benchmark gemessen auf diesem Rechner: "+parts.join(" | ");if(results.size()==2)text+=QString(" | Skalierung: %1").arg(kn::scalingEfficiency(results[0],results[1]),0,'f',2);benchmarkLabel->setText(text);logLine(text+" (lokaler Benchmark, kein Mining)");if(auto*best=kn::bestBenchmark(results)){benchmarkMhps=best->mhPerSec();benchmarkThreadsSaved=best->threads;kn::recordBenchmarkBest(lifetime,benchmarkMhps,benchmarkThreadsSaved);saveLifetime();refreshLifetimeLabel();saveSettings();refreshFinance(0);}},Qt::QueuedConnection);});}
 void runMoneroBenchmark(){
  if(benchmarkThread.joinable())benchmarkThread.join();
  benchmarkRunning=true;benchmarkButton->setEnabled(false);start->setEnabled(false);
  bool fast=moneroFast->isChecked();int selected=threads->value();
  benchmarkLabel->setText(QString("RandomX-Selbsttest + Benchmark läuft (lokal, kein Mining, %1) …").arg(fast?"Fast-Mode, Dataset-Aufbau kann dauern":"Light-Mode"));
  benchmarkThread=std::thread([this,fast,selected]{
   std::string detail;bool selfOk=kn::RandomXEngine::selfTest(detail);
   double khps=0;std::string initDetail;
   if(selfOk){
    std::array<unsigned char,32> seed{};for(int i=0;i<32;++i)seed[i]=static_cast<unsigned char>(i+1);
    kn::RandomXEngine engine;
    if(engine.init(seed.data(),fast,selected,initDetail)){
     std::atomic<quint64> counted{0};std::atomic<bool> stopFlag{false};
     std::vector<std::thread> workers;
     for(int k=0;k<selected;++k)workers.emplace_back([&]{
      randomx_vm* vm=engine.createVm();if(!vm)return;
      std::vector<unsigned char> blob(76,0);unsigned char hash[32];
      for(uint32_t nonce=uint32_t(k);!stopFlag.load();nonce+=uint32_t(selected)){
       kn::moneroSetNonce(blob,nonce);
       kn::RandomXEngine::hash(vm,blob.data(),blob.size(),hash);
       ++counted;
      }
      randomx_destroy_vm(vm);
     });
     auto t0=std::chrono::steady_clock::now();
     std::this_thread::sleep_for(std::chrono::seconds(3));
     stopFlag=true;for(auto&w:workers)w.join();
     double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
     khps=double(counted.load())/secs/1000.0;
    }
   }
   QMetaObject::invokeMethod(this,[this,selfOk,detail,initDetail,khps,fast,selected]{
    benchmarkRunning=false;benchmarkButton->setEnabled(true);start->setEnabled(true);
    logLine(QString::fromStdString(detail));
    if(!initDetail.empty())logLine(QString::fromStdString(initDetail));
    if(selfOk&&khps>0){moneroBenchmarkKhps=khps;QString text=QString("RandomX-Benchmark (%1, %2 Threads): %3 kH/s auf diesem Rechner (lokal gemessen, kein Mining, keine Ertragszusage)").arg(fast?"Fast-Mode":"Light-Mode").arg(selected).arg(khps,0,'f',3);benchmarkLabel->setText(text);logLine(text);}
    else benchmarkLabel->setText("RandomX-Benchmark fehlgeschlagen – siehe Log.");
   },Qt::QueuedConnection);
  });
 }
 QString settingsPath(){auto dir=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(dir);return dir+"/settings.txt";}
 void refreshCoinUi(){
  bool xmr=moneroMode();
  graph->setUnit(coinBox->currentIndex()==2?"H/s":xmr?"kH/s":"MH/s");
  gpuCheck->setEnabled(coinBox->currentIndex()==0);
  benchmarkButton->setText(coinBox->currentIndex()==2?"XelisHash-Benchmark + Selbsttest (lokal, kein Mining)":xmr?"RandomX-Benchmark + Selbsttest (lokal, kein Mining)":"Benchmark starten (lokal, kein Mining)");
  dualHintLabel->setText(dualMode()?"Dual-Modus: Monero und Xelis teilen sich die CPU. Das bringt keinen Mehrertrag – jeder Coin läuft langsamer als allein. Gemeinsamer Temperaturschutz stoppt beide (fail-closed).":"Dual-Threads gelten nur im Dual-Modus (Monero + Xelis).");
  dualHintLabel->setWordWrap(true);
  refreshWalletLabel();refreshMoneroAddressLabel();refreshXelisAddressLabel();refreshFinance(0);
 }
 kn::Settings currentSettings(){syncFieldsToSelected();kn::Settings s;s.pools=pools;s.activePoolName=poolBox->currentText().toStdString();s.failoverReturnMinutes=failoverReturn->value();s.host=host->text().toStdString();s.port=port->value();s.worker=worker->text().toStdString();s.threads=threads->value();s.profile=profile->currentIndex();s.tls=tls->isChecked();s.reconnect=reconnect->isChecked();s.tempLimitC=tempLimit->value();s.watts=watts->value();s.priceEurPerKwh=price->value();s.cpuLimitPercent=cpuLimit->value();s.benchmarkMhPerSec=benchmarkMhps;s.benchmarkThreads=benchmarkThreadsSaved;s.gpuEnabled=gpuCheck->isChecked();s.gpuTempLimitC=gpuTempLimit->value();s.gpuLoadPercent=gpuLoad->value();s.networkDifficulty=difficultyInput->value();s.blockRewardBtc=rewardInput->value();s.btcPriceEur=btcPriceInput->value();s.lhmHost=lhmHostEdit->text().trimmed().toStdString();s.lhmPort=lhmPortEdit->value();s.cpuSensorId=cpuSensorEdit->text().trimmed().toStdString();s.gpuSensorId=gpuSensorEdit->text().trimmed().toStdString();s.stratumDebug=stratumDebugCheck->isChecked();s.coin=coinBox->currentIndex();s.moneroHost=moneroHost->text().trimmed().toStdString();s.moneroPort=moneroPort->value();s.moneroTls=moneroTls->isChecked();s.moneroAddress=moneroAddress->text().trimmed().toStdString();s.moneroWorker=moneroWorker->text().trimmed().toStdString();s.moneroFastMode=moneroFast->isChecked();s.xelisHost=xelisHost->text().trimmed().toStdString();s.xelisPort=xelisPort->value();s.xelisTls=xelisTls->isChecked();s.xelisAddress=xelisAddress->text().trimmed().toStdString();s.xelisWorker=xelisWorker->text().trimmed().toStdString();s.dualMoneroThreads=dualMoneroThreads->value();s.dualXelisThreads=dualXelisThreads->value();return kn::sanitized(s,threads->maximum());}
 void saveSettings(){QFile f(settingsPath());if(f.open(QIODevice::WriteOnly|QIODevice::Text))f.write(QByteArray::fromStdString(kn::serializeSettings(currentSettings())));}
 void applySettings(const kn::Settings&s){pools=s.pools;refreshPoolBox(QString::fromStdString(s.activePoolName));host->setText(QString::fromStdString(s.host));port->setValue(s.port);worker->setText(QString::fromStdString(s.worker));failoverReturn->setValue(s.failoverReturnMinutes);{QSignalBlocker block(profile);profile->setCurrentIndex(s.profile);}threads->setValue(s.threads);tls->setChecked(s.tls);reconnect->setChecked(s.reconnect);tempLimit->setValue(s.tempLimitC);watts->setValue(s.watts);price->setValue(s.priceEurPerKwh);cpuLimit->setValue(s.cpuLimitPercent);benchmarkMhps=s.benchmarkMhPerSec;benchmarkThreadsSaved=s.benchmarkThreads;gpuCheck->setChecked(s.gpuEnabled);gpuTempLimit->setValue(s.gpuTempLimitC);gpuLoad->setValue(s.gpuLoadPercent);difficultyInput->setValue(s.networkDifficulty);rewardInput->setValue(s.blockRewardBtc);btcPriceInput->setValue(s.btcPriceEur);lhmHostEdit->setText(QString::fromStdString(s.lhmHost));lhmPortEdit->setValue(s.lhmPort);cpuSensorEdit->setText(QString::fromStdString(s.cpuSensorId));gpuSensorEdit->setText(QString::fromStdString(s.gpuSensorId));stratumDebugCheck->setChecked(s.stratumDebug);{QSignalBlocker block(coinBox);coinBox->setCurrentIndex(s.coin);}moneroHost->setText(QString::fromStdString(s.moneroHost));moneroPort->setValue(s.moneroPort);moneroTls->setChecked(s.moneroTls);moneroAddress->setText(QString::fromStdString(s.moneroAddress));moneroWorker->setText(QString::fromStdString(s.moneroWorker));moneroFast->setChecked(s.moneroFastMode);xelisHost->setText(QString::fromStdString(s.xelisHost));xelisPort->setValue(s.xelisPort);xelisTls->setChecked(s.xelisTls);xelisAddress->setText(QString::fromStdString(s.xelisAddress));xelisWorker->setText(QString::fromStdString(s.xelisWorker));dualMoneroThreads->setValue(s.dualMoneroThreads);dualXelisThreads->setValue(s.dualXelisThreads);refreshCoinUi();if(pools.empty()){kn::PoolProfile p;p.name="Pool 1";p.host=s.host;p.port=s.port;p.tls=s.tls;p.worker=s.worker;pools={p};refreshPoolBox("Pool 1");}refreshGpuStatus();refreshFinance(0);}
 void loadSettings(){QFile f(settingsPath());if(!f.open(QIODevice::ReadOnly|QIODevice::Text))return;if(f.size()>qint64(kn::kMaxSettingsBytes)){logLine("Einstellungsdatei zu gross, Standardwerte werden verwendet.");return;}auto s=kn::parseSettings(QString::fromUtf8(f.readAll()).toStdString(),threads->maximum());applySettings(s);if(benchmarkMhps>0){kn::recordBenchmarkBest(lifetime,benchmarkMhps,benchmarkThreadsSaved);benchmarkLabel->setText(QString("Benchmark (gespeichert): %1 MH/s mit %2 Threads").arg(benchmarkMhps,0,'f',4).arg(benchmarkThreadsSaved));}}
 void exportSettingsGui(){QString path=QFileDialog::getSaveFileName(this,"Einstellungen exportieren (ohne Passwort)","knminer-einstellungen.txt","Text (*.txt)");if(path.isEmpty())return;QFile f(path);if(f.open(QIODevice::WriteOnly|QIODevice::Text)){f.write(QByteArray::fromStdString(kn::exportSettings(currentSettings(),threads->maximum())));logLine("Einstellungen exportiert (ohne Passwort): "+path);}else logLine("Einstellungs-Export fehlgeschlagen: "+path);}
 void importSettingsGui(){if(requested){logLine("Import nur im gestoppten Zustand moeglich.");return;}QString path=QFileDialog::getOpenFileName(this,"Einstellungen importieren","","Text (*.txt);;Alle Dateien (*)");if(path.isEmpty())return;QFile f(path);if(!f.open(QIODevice::ReadOnly|QIODevice::Text)){logLine("Import-Datei konnte nicht gelesen werden: "+path);return;}QByteArray data=f.read(qint64(kn::kMaxSettingsBytes)+1);kn::Settings imported;std::string error;if(!kn::importSettings(data.toStdString(),threads->maximum(),imported,error)){logLine("Import abgelehnt: "+QString::fromStdString(error));return;}applySettings(imported);saveSettings();logLine("Einstellungen importiert (Passwort unverändert, wird nie importiert): "+path);}
 void resetSettingsGui(){if(requested){logLine("Standardwerte nur im gestoppten Zustand moeglich.");return;}applySettings(kn::defaultSettings(threads->maximum()));pass->setText("x");saveSettings();logLine("Standardwerte wiederhergestellt (GPU aus, Passwort zurueckgesetzt).");}
 void closeEvent(QCloseEvent*event)override{if(requested)accumulateLifetime();saveLifetime();saveSettings();QWidget::closeEvent(event);}
public: Window(){setWindowTitle(QString("KN Bitcoin Miner %1 – C++").arg(kn::kAppVersionLabel));versionLabel->setText(QString("Version %1 | Fehlerlog: %2 (rotierend, ohne Passwort)").arg(kn::kAppVersionLabel,logPath()));versionLabel->setWordWrap(true);log->setMaximumBlockCount(500);sock.setPeerVerifyMode(QSslSocket::VerifyPeer);sock2.setPeerVerifyMode(QSslSocket::VerifyPeer);{QSslConfiguration cfg=QSslConfiguration::defaultConfiguration();cfg.setProtocol(QSsl::TlsV1_2OrLater);sock.setSslConfiguration(cfg);sock2.setSslConfiguration(cfg);};resize(760,780);setStyleSheet("QWidget{background:#20242b;color:#eeeeee;} QLineEdit,QSpinBox,QPlainTextEdit,QPushButton,QComboBox{background:#343b45;padding:5px;}");auto content=new QWidget;auto l=new QVBoxLayout(content);auto scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setWidget(content);auto outer=new QVBoxLayout(this);outer->addWidget(scroll);auto f=new QFormLayout;port->setRange(1,65535);port->setValue(3333);threads->setRange(1,qMax(1,QThread::idealThreadCount()));threads->setValue(1);pass->setEchoMode(QLineEdit::Password);coinBox->addItems({"Bitcoin (SHA-256d)","Monero (RandomX)","Xelis (XelisHash v3)","Dual: Monero + Xelis"});f->addRow("Coin / Modus",coinBox);f->addRow("Pool-Profil (Bitcoin)",poolBox);auto poolButtons=new QHBoxLayout;poolButtons->addWidget(addPool);poolButtons->addWidget(removePool);f->addRow(poolButtons);f->addRow(activePoolLabel);failoverReturn->setRange(0,1440);failoverReturn->setValue(10);f->addRow("Rückkehr zum Hauptpool (Min, 0 = nie)",failoverReturn);f->addRow("Pool-Host",host);f->addRow("Port",port);f->addRow("Worker / Wallet",worker);f->addRow(walletLabel);f->addRow(setupButton);connect(worker,&QLineEdit::textChanged,this,[this](const QString&){refreshWalletLabel();});connect(setupButton,&QPushButton::clicked,this,[this]{if(requested){logLine("Ersteinrichtung nur im gestoppten Zustand.");return;}runSetupDialog();});moneroHost->setText("de.monero.herominers.com");moneroPort->setRange(1,65535);moneroPort->setValue(1111);moneroAddress->setText("46npDJALdFvLAngwYWFPaLL3YW28SxtmWR6N8cQJU1C1DPS17D69Ju3e1GQUsvbstkEPQFmpGjSmCZDyNfSQiHzJPHHq7Ke");moneroFast->setChecked(true);
f->addRow("Monero-Pool-Host",moneroHost);f->addRow("Monero-Port",moneroPort);f->addRow(moneroTls);f->addRow("Öffentliche Monero-Adresse",moneroAddress);f->addRow(moneroAddressLabel);f->addRow("Monero-Workername",moneroWorker);f->addRow(moneroFast);
xelisHost->setText("de.xelis.herominers.com");xelisPort->setRange(1,65535);xelisPort->setValue(1225);
xelisAddress->setPlaceholderText("xel:… (öffentliche Adresse, keine Seed-Phrase)");
dualMoneroThreads->setRange(1,qMax(1,QThread::idealThreadCount()));dualMoneroThreads->setValue(4);
dualXelisThreads->setRange(1,qMax(1,QThread::idealThreadCount()));dualXelisThreads->setValue(4);
f->addRow("Xelis-Pool-Host",xelisHost);f->addRow("Xelis-Port",xelisPort);f->addRow(xelisTls);
f->addRow("Öffentliche Xelis-Adresse",xelisAddress);f->addRow(xelisAddressLabel);
f->addRow("Xelis-Workername",xelisWorker);
f->addRow("Dual: Monero-Threads",dualMoneroThreads);f->addRow("Dual: Xelis-Threads",dualXelisThreads);
f->addRow(dualHintLabel);
connect(xelisAddress,&QLineEdit::textChanged,this,[this](const QString&){refreshXelisAddressLabel();});
connect(moneroAddress,&QLineEdit::textChanged,this,[this](const QString&){refreshMoneroAddressLabel();});
connect(coinBox,&QComboBox::currentIndexChanged,this,[this](int){maxRate=0;xelisMaxRate=0;history.clear();graph->update();refreshCoinUi();saveSettings();logLine(dualMode()?"Dual-Modus (Monero + Xelis) gewählt. Aufteilung bringt keinen Mehrertrag.":coinBox->currentIndex()==2?"Xelis-Modus (XelisHash v3) gewählt.":moneroMode()?"Monero-Modus (RandomX) gewählt. Bitcoin-Einstellungen bleiben erhalten.":"Bitcoin-Modus (SHA-256d) gewählt.");});
f->addRow("Passwort (Bitcoin-Pool)",pass);f->addRow("CPU-Threads",threads);f->addRow(tls);reconnect->setChecked(true);f->addRow(reconnect);profile->addItems({"Energiesparen","Ausgewogen","Leistung","Manuell"});f->addRow("Profil",profile);cpuLimit->setRange(10,100);cpuLimit->setValue(100);cpuLimit->setSuffix(" % CPU-Limit (manuell)");f->addRow(cpuLimit);connect(profile,&QComboBox::currentIndexChanged,this,[this](int i){auto plan=kn::profilePlan(i,threads->maximum(),threads->value(),cpuLimit->value());threads->setValue(plan.threads);if(i<3)cpuLimit->setValue(plan.dutyPercent);dutyPercent=plan.dutyPercent;});connect(cpuLimit,&QSpinBox::valueChanged,this,[this](int v){if(profile->currentIndex()==3)dutyPercent=v;});watts->setRange(0,1000);watts->setValue(35);price->setRange(0,5);price->setDecimals(3);price->setValue(0.35);f->addRow("Geschätzte Leistung (W)",watts);f->addRow("Strompreis (EUR/kWh)",price);f->addRow(cost);difficultyInput->setRange(0,1e15);difficultyInput->setDecimals(0);difficultyInput->setValue(0);f->addRow("Netzwerk-Difficulty (0 = unbekannt)",difficultyInput);rewardInput->setRange(0,50);rewardInput->setDecimals(6);rewardInput->setValue(3.125);f->addRow("Blockbelohnung (BTC, Annahme)",rewardInput);btcPriceInput->setRange(0,10000000);btcPriceInput->setDecimals(2);btcPriceInput->setValue(0);f->addRow("BTC-Preis (EUR, 0 = unbekannt)",btcPriceInput);f->addRow(financeLabel);connect(difficultyInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(rewardInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(btcPriceInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(watts,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(price,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(poolBox,&QComboBox::currentIndexChanged,this,[this](int i){if(i>=0&&i<int(pools.size()))applyPool(pools[size_t(i)]);});
connect(addPool,&QPushButton::clicked,this,[this]{syncFieldsToSelected();kn::PoolProfile p;p.name="Pool "+std::to_string(pools.size()+1);for(int n=1;;++n){bool taken=false;for(auto&q:pools)if(q.name==p.name)taken=true;if(!taken)break;p.name="Pool "+std::to_string(pools.size()+1+n);}p.host=host->text().toStdString();p.port=port->value();p.tls=tls->isChecked();p.worker=worker->text().toStdString();p.priority=int(pools.size())*10;pools.push_back(p);refreshPoolBox(QString::fromStdString(p.name));applyPool(p);saveSettings();});
connect(removePool,&QPushButton::clicked,this,[this]{int i=poolBox->currentIndex();if(i<0||pools.size()<=1)return;pools.erase(pools.begin()+i);refreshPoolBox(pools.empty()?QString():QString::fromStdString(pools.front().name));if(!pools.empty())applyPool(pools.front());saveSettings();});
connectTimer.setSingleShot(true);connect(&connectTimer,&QTimer::timeout,this,[this]{if(moneroMode()){if(requested&&!xmrLoggedIn)moneroReconnect("Pool-Timeout: kein Monero-Login innerhalb von 15 s.");return;}if(requested&&!session.authorized()){logLine("Pool-Timeout: keine Autorisierung innerhalb von 15 s.");failoverToNext(kn::PoolFailure::Timeout);}});connect(&keepaliveTimer,&QTimer::timeout,this,[this]{if(requested&&xmrLoggedIn)sendMonero(kn::moneroKeepalivedMessage(9,xmrSessionId.toStdString()));});
returnTimer.setSingleShot(true);connect(&returnTimer,&QTimer::timeout,this,[this]{if(requested&&failover.shouldReturnToPrimary(QDateTime::currentMSecsSinceEpoch())){logLine("Rückkehr zum Hauptpool.");failover.returnToPrimary(QDateTime::currentMSecsSinceEpoch());halt();session.reset();en1.clear();enSize=0;job={};pending.clear();intentionalSwitch=true;sock.abort();connectPool();}});
retry.setSingleShot(true);connect(&retry,&QTimer::timeout,this,[this]{if(dualMode())connectMonero();else connectPool();});
connectTimerXelis.setSingleShot(true);connect(&connectTimerXelis,&QTimer::timeout,this,[this]{if(requested&&xelisMode()&&!xelAuthorized)xelisReconnect("Pool-Timeout: keine Xelis-Autorisierung innerhalb von 15 s.");});
connect(&retryXelis,&QTimer::timeout,this,[this]{connectXelis();});
auto helloXelis=[this]{sendXelis(kn::xelisSubscribeMessage(1));};
connect(&sock2,&QSslSocket::encrypted,this,helloXelis);
connect(&sock2,&QSslSocket::connected,this,[this,helloXelis]{if(!xelisTls->isChecked())helloXelis();});
connect(&sock2,&QSslSocket::readyRead,this,[this]{readXelis();});
connect(&sock2,&QSslSocket::disconnected,this,[this]{lostXelis();});
connect(&sock2,&QSslSocket::sslErrors,this,[this](const QList<QSslError>&errors){for(const auto&e:errors)logLine("Xelis-TLS-Fehler (Zertifikat wird nicht ignoriert): "+e.errorString());sock2.abort();lostXelis();});
connect(&sock2,&QSslSocket::errorOccurred,this,[this](auto){logLine(sock2.errorString());if(sock2.state()!=QAbstractSocket::UnconnectedState)sock2.abort();lostXelis();});l->addLayout(f);cpuLabel->setText(QString("CPU: %1 | %2 Kerne / %3 Threads | %4 | SHA-NI-Pfad: OpenSSL entscheidet (kein eigener Pfad)").arg(QString::fromStdString(cpuInfo.model.empty()?cpuInfo.vendor:cpuInfo.model)).arg(cpuInfo.physicalCores>0?QString::number(cpuInfo.physicalCores):QString("?")).arg(cpuInfo.logicalThreads).arg(QString::fromStdString(kn::featureSummary(cpuInfo.features))));cpuLabel->setWordWrap(true);l->addWidget(cpuLabel);auto dash=new QGroupBox("Dashboard");auto dashLayout=new QVBoxLayout(dash);dashLayout->addWidget(dashboardLabel);configLabel->setWordWrap(true);dashLayout->addWidget(configLabel);etaLabel->setWordWrap(true);dashLayout->addWidget(etaLabel);dashLayout->addWidget(status);dashLayout->addWidget(rate);dashLayout->addWidget(statsLabel);dashLayout->addWidget(graph);graph->setHistory(&history);dashLayout->addWidget(lifetimeLabel);auto exportButtons=new QHBoxLayout;exportButtons->addWidget(exportCsvButton);exportButtons->addWidget(exportJsonButton);dashLayout->addLayout(exportButtons);auto settingsButtons=new QHBoxLayout;settingsButtons->addWidget(exportSettingsButton);settingsButtons->addWidget(importSettingsButton);settingsButtons->addWidget(resetSettingsButton);dashLayout->addLayout(settingsButtons);dashLayout->addWidget(versionLabel);connect(exportSettingsButton,&QPushButton::clicked,this,[this]{exportSettingsGui();});connect(importSettingsButton,&QPushButton::clicked,this,[this]{importSettingsGui();});connect(resetSettingsButton,&QPushButton::clicked,this,[this]{resetSettingsGui();});connect(exportCsvButton,&QPushButton::clicked,this,[this]{exportStats(false);});connect(exportJsonButton,&QPushButton::clicked,this,[this]{exportStats(true);});l->addWidget(dash);auto gpuBox=new QGroupBox("GPU / OpenCL (experimentell)");auto gpuLayout=new QVBoxLayout(gpuBox);gpuLayout->addWidget(gpuLabel);gpuLayout->addWidget(gpuCheck);gpuTempLimit->setRange(40,110);gpuTempLimit->setValue(80);gpuTempLimit->setSuffix(" °C GPU-Stopp");gpuLayout->addWidget(gpuTempLimit);gpuLoad->setRange(10,100);gpuLoad->setValue(100);gpuLoad->setSuffix(" % GPU-Lastlimit");gpuLayout->addWidget(gpuLoad);gpuLayout->addWidget(gpuSelfTestButton);gpuLayout->addWidget(gpuStatusLabel);l->addWidget(gpuBox);connect(gpuCheck,&QCheckBox::toggled,this,[this](bool){refreshGpuStatus();saveSettings();});connect(gpuTempLimit,&QSpinBox::valueChanged,this,[this](int){refreshGpuStatus();});connect(gpuSelfTestButton,&QPushButton::clicked,this,[this]{runGpuSelfTest();});l->addWidget(benchmarkButton);l->addWidget(benchmarkLabel);connect(benchmarkButton,&QPushButton::clicked,this,[this]{runBenchmark();});tempLimit->setRange(60,90);tempLimit->setValue(80);f->addRow("Temperatur-Stopp (°C)",tempLimit);lhmPortEdit->setRange(1,65535);lhmPortEdit->setValue(8085);lhmPortEdit->setSuffix(" (Standard: 8085)");lhmPortEdit->setToolTip("Port des LibreHardwareMonitor-Webservers. Standard ist 8085. Das Mausrad ändert diesen Wert nicht mehr; nur Klick/Tastatur.");f->addRow("LibreHardwareMonitor-Host (data.json)",lhmHostEdit);f->addRow("LibreHardwareMonitor-Port",lhmPortEdit);cpuSensorEdit->setPlaceholderText("leer = automatisch, z. B. /amdcpu/0/temperature/2");gpuSensorEdit->setPlaceholderText("leer = automatisch");f->addRow("CPU-Sensor-ID (optional)",cpuSensorEdit);f->addRow("GPU-Sensor-ID (optional)",gpuSensorEdit);l->addWidget(tempLabel);sensorInfoLabel->setWordWrap(true);l->addWidget(sensorInfoLabel);l->addWidget(sensorTestButton);l->addWidget(sensorListButton);l->addWidget(stratumDebugCheck);connect(stratumDebugCheck,&QCheckBox::toggled,this,[this](bool on){saveSettings();logLine(on?"Stratum-Debug an: ein-/ausgehende Pool-Nachrichten werden maskiert protokolliert (kein Passwort).":"Stratum-Debug aus.");});connect(sensorListButton,&QPushButton::clicked,this,[this]{lastSensorList.clear();logLine("Sensorliste wird beim nächsten data.json-Abruf ins Log geschrieben …");pollSensor();});auto sensorChanged=[this]{saveSettings();pollSensor();};connect(lhmHostEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(cpuSensorEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(gpuSensorEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(lhmPortEdit,&QSpinBox::editingFinished,this,sensorChanged);connect(sensorTestButton,&QPushButton::clicked,this,[this]{saveSettings();logLine(QString("Sensor-Verbindungstest: http://%1:%2/data.json").arg(lhmHostEdit->text()).arg(lhmPortEdit->value()));pollSensor();});connect(&sensor,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus st){bool ok=false;double v=QString::fromUtf8(sensor.readAllStandardOutput().left(1024)).trimmed().toDouble(&ok);if(ok&&code==0&&st==QProcess::NormalExit&&kn::plausibleTemperatureC(v)){temperature=v;cpuSensorName="WMI-Sensor (Maximum)";sensorSource="WMI-Fallback";sampleAge.restart();sensorProblem="Messwert frisch (WMI-Fallback)";}checkThermal();});connect(&gpuSensor,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus st){bool ok=false;double v=QString::fromUtf8(gpuSensor.readAllStandardOutput().left(1024)).trimmed().toDouble(&ok);if(ok&&code==0&&st==QProcess::NormalExit&&kn::plausibleTemperatureC(v)){gpuTemperature=v;gpuSensorName="WMI-Sensor (Maximum)";gpuSampleAge.restart();}refreshGpuStatus();});connect(&thermalTimer,&QTimer::timeout,this,[this]{pollSensor();});thermalTimer.start(3000);pollSensor();l->addWidget(start);l->addWidget(stop);log->setReadOnly(true);l->addWidget(log);connect(start,&QPushButton::clicked,this,[this]{
if(xelisMode()){
 auto xcheck=kn::checkXelisAddress(xelisAddress->text().trimmed().toStdString());
 if(xelisHost->text().trimmed().isEmpty()){QMessageBox::warning(this,"Xelis-Pool fehlt","Bitte Xelis-Pool-Host eintragen (z. B. de.xelis.herominers.com, Port 1225).");return;}
 if(!xcheck.ok){QMessageBox::warning(this,"Xelis-Adresse prüfen",QString::fromStdString(xcheck.problem));return;}
 if(dualMode()){
  auto mcheck=kn::checkMoneroAddress(moneroAddress->text().trimmed().toStdString());
  if(moneroHost->text().trimmed().isEmpty()){QMessageBox::warning(this,"Monero-Pool fehlt","Bitte Monero-Pool-Host eintragen (z. B. de.monero.herominers.com, Port 1111).");return;}
  if(mcheck.kind==kn::MoneroAddressKind::Invalid){QMessageBox::warning(this,"Monero-Adresse prüfen",QString::fromStdString(mcheck.problem));return;}
  auto split=kn::validateDualSplit(dualMoneroThreads->value(),dualXelisThreads->value(),threads->maximum());
  if(!split.ok){QMessageBox::warning(this,"Dual-Aufteilung prüfen",QString::fromStdString(split.problem));return;}
  if(QMessageBox::question(this,"Dual-Mining wirklich starten?",QString("Monero-Pool: %1:%2, %3 Threads\nXelis-Pool: %4:%5, %6 Threads\nMonero-Adresse: %7\nXelis-Adresse: %8\nStromkosten (deine Angaben): %9 EUR/Tag\n\nBeide Coins teilen sich die CPU: Das bringt keinen Mehrertrag, jeder Coin läuft langsamer als allein. Mining startet nur mit dieser Bestätigung und nie automatisch. Ertrag ist klein und nicht zugesagt; Stromkosten können ihn übersteigen. Xelis hat einen dünnen Markt. Gemeinsamer Temperaturschutz stoppt beide (fail-closed).\n\nJetzt verbinden und minen?").arg(moneroHost->text()).arg(moneroPort->value()).arg(dualMoneroThreads->value()).arg(xelisHost->text()).arg(xelisPort->value()).arg(dualXelisThreads->value()).arg(QString::fromStdString(kn::maskWorker(moneroAddress->text().trimmed().toStdString())),QString::fromStdString(kn::maskWorker(xelisAddress->text().trimmed().toStdString()))).arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
 }else{
  if(QMessageBox::question(this,"Xelis-Mining wirklich starten?",QString("Pool: %1:%2%3\nAdresse: %4\nWorker: %5\nStromkosten (deine Angaben): %6 EUR/Tag\n\nMining startet nur mit dieser Bestätigung und nie automatisch. Ertrag ist klein und nicht zugesagt; Stromkosten können ihn übersteigen. Xelis hat einen dünnen Markt, der Kurs kann schnell fallen. Temperaturgrenzen bleiben aktiv (fail-closed).\n\nJetzt verbinden und minen?").arg(xelisHost->text()).arg(xelisPort->value()).arg(xelisTls->isChecked()?", TLS":"",QString::fromStdString(kn::maskWorker(xelisAddress->text().trimmed().toStdString())),xelisWorker->text()).arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
 }
 if(!safe()){logLine("Mining blockiert: kein sicherer CPU-Temperaturwert.");return;}
 saveSettings();stats.reset();xelisStats.reset();sessionSnapshot={};history.clear();graph->update();maxRate=0;xelisMaxRate=0;miningClock.restart();++lifetime.sessions;saveLifetime();refreshLifetimeLabel();start->setEnabled(false);coinBox->setEnabled(false);requested=true;attempts=0;attempts2=0;
 if(dualMode()){connectMonero();connectXelis();}else connectXelis();
 return;
}
if(moneroMode()){
 auto check=kn::checkMoneroAddress(moneroAddress->text().trimmed().toStdString());
 if(moneroHost->text().trimmed().isEmpty()){QMessageBox::warning(this,"Monero-Pool fehlt","Bitte Monero-Pool-Host eintragen (z. B. de.monero.herominers.com, Port 1111).");return;}
 if(check.kind==kn::MoneroAddressKind::Invalid){QMessageBox::warning(this,"Monero-Adresse prüfen",QString::fromStdString(check.problem));return;}
 if(QMessageBox::question(this,"Monero-Mining wirklich starten?",QString("Pool: %1:%2%3\nAdresse: %4\nWorker: %5\nModus: %6\nStromkosten (deine Angaben): %7 EUR/Tag\n\nMining startet nur mit dieser Bestätigung und nie automatisch. Ertrag ist klein und nicht zugesagt; Stromkosten können ihn übersteigen. Temperaturgrenzen bleiben aktiv (fail-closed).\n\nJetzt verbinden und minen?").arg(moneroHost->text()).arg(moneroPort->value()).arg(moneroTls->isChecked()?", TLS":"",QString::fromStdString(kn::maskWorker(moneroAddress->text().trimmed().toStdString())),moneroWorker->text(),moneroFast->isChecked()?"Fast-Mode (~2 GB RAM)":"Light-Mode (256 MB)").arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
 if(!safe()){logLine("Mining blockiert: kein sicherer CPU-Temperaturwert.");return;}
 saveSettings();stats.reset();sessionSnapshot={};history.clear();graph->update();maxRate=0;miningClock.restart();++lifetime.sessions;saveLifetime();refreshLifetimeLabel();start->setEnabled(false);coinBox->setEnabled(false);requested=true;attempts=0;connectMonero();return;
}
if(host->text().isEmpty()||worker->text().isEmpty()){runSetupDialog();return;}if(!walletStartAllowed())return;if(QMessageBox::question(this,"Mining wirklich starten?",QString("Pool: %1:%2%3\nWorker: %4\nStromkosten (deine Angaben): %5 EUR/Tag\n\nMining startet nur mit dieser Bestätigung und nie automatisch. CPU/GPU-Mining ist gegenüber ASICs wirtschaftlich weit unterlegen – keine Gewinnzusage. Temperaturgrenzen bleiben aktiv.\n\nJetzt verbinden und minen?").arg(host->text()).arg(port->value()).arg(tls->isChecked()?", TLS":"").arg(worker->text()).arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;if(!safe()){logLine("Mining blockiert: kein sicherer CPU-Temperaturwert.");return;}saveSettings();rebuildFailover();if(!failover.current()){logLine("Kein aktivierter Pool konfiguriert.");return;}stats.reset();sessionSnapshot={};history.clear();graph->update();maxRate=0;miningClock.restart();++lifetime.sessions;saveLifetime();refreshLifetimeLabel();start->setEnabled(false);coinBox->setEnabled(false);requested=true;attempts=0;connectPool();});connect(stop,&QPushButton::clicked,this,[this]{closeMining();});auto hello=[this]{if(moneroMode()){sendMonero(kn::moneroLoginMessage(1,moneroAddress->text().trimmed().toStdString(),moneroWorker->text().trimmed().toStdString()));return;}if(session.onConnected())send("mining.subscribe",{"KNMiner/1.0.1"},1);};connect(&sock,&QSslSocket::encrypted,this,hello);connect(&sock,&QSslSocket::connected,this,[this,hello]{if(!tls->isChecked())hello();});connect(&sock,&QSslSocket::readyRead,this,[this]{if(moneroMode())readMonero();else read();});connect(&sock,&QSslSocket::disconnected,this,[this]{lost();});connect(&sock,&QSslSocket::sslErrors,this,[this](const QList<QSslError>&errors){for(const auto&e:errors)logLine("TLS-Fehler (Zertifikat wird nicht ignoriert): "+e.errorString());sock.abort();lost();});connect(&sock,&QSslSocket::errorOccurred,this,[this](auto){logLine(sock.errorString());if(sock.state()!=QAbstractSocket::UnconnectedState)sock.abort();lost();});connect(&timer,&QTimer::timeout,this,[this]{cost->setText(QString("Stromkosten bei Dauerbetrieb: %1 EUR/Tag, %2 EUR/Monat").arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2).arg(kn::electricityCostPerMonthEur(watts->value(),price->value()),0,'f',2));quint64 h=hashes.exchange(0);stats.totalHashes+=h;quint64 xh=xelisHashes.exchange(0);xelisStats.totalHashes+=xh;qint64 nowMs=rateClock.isValid()?rateClock.elapsed():0;double intervalSec=lastRateMs>0?double(nowMs-lastRateMs)/1000.0:1.0;lastRateMs=nowMs;if(intervalSec<=0)intervalSec=1.0;bool xmr=moneroMode();double divisor=xmr?1e3:1e6;QString unit=xmr?"kH/s":"MH/s";double current=double(h)/intervalSec/divisor;if(requested)maxRate=qMax(maxRate,current);rate->setText(QString::number(current,'f',xmr?3:4)+" "+unit+" (ca.)");double elapsed=miningClock.isValid()?miningClock.elapsed()/1000.0:0;double avgDisplay=elapsed>0?double(stats.totalHashes)/elapsed/divisor:0;dashboardLabel->setText(QString("Hashrate aktuell/Ø/max: %1 / %2 / %3 %5 | CPU-Limit aktiv: %4 %").arg(current,0,'f',xmr?3:4).arg(avgDisplay,0,'f',xmr?3:4).arg(maxRate,0,'f',xmr?3:4).arg(dutyPercent.load()).arg(unit));{int shownThreads=requested&&activeThreads>0?activeThreads:threads->value();double expected=kn::expectedMhPerSec(benchmarkMhps,benchmarkThreadsSaved,shownThreads,dutyPercent.load());configLabel->setText(QString("Aktive Konfiguration: %1 Thread(s), %2%3").arg(shownThreads).arg(QString::fromStdString(kn::dutyExplanation(profile->currentIndex(),baseDuty(),dutyPercent.load()))).arg(xmr?QString(" | Monero/RandomX %1%2").arg(moneroFast->isChecked()?"Fast-Mode":"Light-Mode",moneroBenchmarkKhps>0?QString(" | Benchmark: %1 kH/s").arg(moneroBenchmarkKhps,0,'f',3):QString(" | noch kein RandomX-Benchmark")):expected>0?QString(" | aus Benchmark erwartet: ca. %1 MH/s (Benchmark %2 MH/s mit %3 Threads, ohne Limit)").arg(expected,0,'f',4).arg(benchmarkMhps,0,'f',4).arg(benchmarkThreadsSaved):QString(" | kein Benchmark gespeichert")));double etaRate=stats.averageMhPerSec(elapsed)>0?stats.averageMhPerSec(elapsed):expected;
if(xmr){
 double khps=avgDisplay>0?avgDisplay:moneroBenchmarkKhps;
 if(requested&&xmrJob.ok&&khps>0){
  double etaSec=kn::moneroShareEtaSeconds(xmrJob.target.difficulty,khps*1000);
  etaLabel->setText(QString("Monero-Pool-Difficulty ca. %1: erwartete Zeit bis zu einer Share %2 bei %3 kH/s (statistischer Mittelwert, keine Zusage). Eingereicht ist nicht akzeptiert – erst die Pool-Bestätigung zählt. Auszahlung erst ab der Grenze deines Pools.").arg(xmrJob.target.difficulty,0,'f',0).arg(formatEtaSeconds(etaSec)).arg(khps,0,'f',3));
 }else etaLabel->setText("Monero-Difficulty/Share-Erwartung: erscheint nach dem Verbinden (Difficulty / Hashrate).");
}else if(requested&&difficulty>0&&etaRate>0){QString eta=QString("Pool-Difficulty %1: erwartete Zeit bis zu einer Share (statistischer Mittelwert, keine Zusage): %2 bei %3 MH/s. Eingereicht ist nicht akzeptiert – erst die Pool-Bestätigung zählt.").arg(difficulty,0,'g',10).arg(QString::fromStdString(kn::formatShareEta(difficulty,etaRate))).arg(etaRate,0,'f',4);if(kn::shareEtaUnrealistic(difficulty,etaRate))eta+=" WARNUNG: Das ist für diese Hashrate unrealistisch. Prüfe beim Pool, ob Vardiff die Difficulty senkt oder ob es einen Port für niedrige Difficulty gibt; sonst kommt praktisch nie eine Share zustande.";etaLabel->setText(eta);}else etaLabel->setText("Pool-Difficulty/Share-Erwartung: erscheint nach dem Verbinden (Difficulty x 2^32 / Hashrate).");}if(requested){history.push(elapsed,current);graph->update();accumulateLifetime();if(++tickCount%10==0)saveLifetime();refreshFinance(stats.averageMhPerSec(elapsed));}statsLabel->setText(QString("Eingereicht: %1 | Akzeptiert (Pool): %2 | Abgelehnt: %3 | Veraltet/verworfen: %4 | Ø %5 %7 | Laufzeit: %6 s").arg(stats.submitted).arg(stats.accepted).arg(stats.rejected).arg(stats.stale).arg(avgDisplay,0,'f',xmr?3:4).arg(qint64(elapsed)).arg(unit));
if(xelisMode()){
 double xelisCurrent=intervalSec>0?double(xh)/intervalSec:0;
 double xelisAvg=elapsed>0?double(xelisStats.totalHashes)/elapsed:0;
 if(requested)xelisMaxRate=qMax(xelisMaxRate,xelisCurrent);
 double xelisEtaRate=xelisAvg>0?xelisAvg:(xelisCurrent>0?xelisCurrent:xelisBenchmarkHps);
 QString xelisEta=(requested&&xelDifficulty>0&&xelisEtaRate>0)?QString("Xelis-Difficulty %1: erwartete Zeit bis zu einer Share %2 bei %3 H/s (statistischer Mittelwert, keine Zusage).").arg(qulonglong(xelDifficulty)).arg(formatEtaSeconds(kn::xelisShareEtaSeconds(double(xelDifficulty),xelisEtaRate))).arg(xelisEtaRate,0,'f',1):QString("Xelis-Difficulty/Share-Erwartung: erscheint nach dem Verbinden (Difficulty / Hashrate).");
 if(dualMode()){
  dashboardLabel->setText(QString("Dual: Monero %1 kH/s (%2 Threads) | Xelis %3 H/s (%4 Threads) | CPU-Limit aktiv: %5 % – Aufteilung bringt keinen Mehrertrag").arg(current,0,'f',3).arg(dualMoneroThreads->value()).arg(xelisCurrent,0,'f',1).arg(dualXelisThreads->value()).arg(dutyPercent.load()));
  rate->setText(QString("%1 kH/s XMR + %2 H/s XEL").arg(current,0,'f',3).arg(xelisCurrent,0,'f',1));
  etaLabel->setText(etaLabel->text()+" "+xelisEta);
  statsLabel->setText(QString("Monero eingereicht/akzeptiert/abgelehnt/veraltet: %1/%2/%3/%4 | Xelis: %5/%6/%7/%8 | Laufzeit: %9 s").arg(stats.submitted).arg(stats.accepted).arg(stats.rejected).arg(stats.stale).arg(xelisStats.submitted).arg(xelisStats.accepted).arg(xelisStats.rejected).arg(xelisStats.stale).arg(qint64(elapsed)));
 }else{
  dashboardLabel->setText(QString("Xelis-Hashrate aktuell/Ø/max: %1 / %2 / %3 H/s | CPU-Limit aktiv: %4 %").arg(xelisCurrent,0,'f',1).arg(xelisAvg,0,'f',1).arg(xelisMaxRate,0,'f',1).arg(dutyPercent.load()));
  rate->setText(QString::number(xelisCurrent,'f',1)+" H/s (ca.)");
  etaLabel->setText(xelisEta+" Eingereicht ist nicht akzeptiert – erst die Pool-Bestätigung zählt. Auszahlung erst ab der Grenze deines Pools.");
  statsLabel->setText(QString("Xelis eingereicht: %1 | Akzeptiert (Pool): %2 | Abgelehnt: %3 | Veraltet/verworfen: %4 | Ø %5 H/s | Laufzeit: %6 s").arg(xelisStats.submitted).arg(xelisStats.accepted).arg(xelisStats.rejected).arg(xelisStats.stale).arg(xelisAvg,0,'f',1).arg(qint64(elapsed)));
  if(requested){history.push(elapsed,xelisCurrent);graph->update();}
 }
 etaLabel->setWordWrap(true);dashboardLabel->setWordWrap(true);statsLabel->setWordWrap(true);
}
});timer.start(1000);rateClock.start();{auto*guard=new WheelGuard(this);for(auto*w:findChildren<QAbstractSpinBox*>()){w->installEventFilter(guard);w->setFocusPolicy(Qt::StrongFocus);}for(auto*w:findChildren<QComboBox*>()){w->installEventFilter(guard);w->setFocusPolicy(Qt::StrongFocus);}for(auto*w:findChildren<QAbstractSlider*>()){w->installEventFilter(guard);w->setFocusPolicy(Qt::StrongFocus);}}loadLifetime();loadSettings();pollSensor();QTimer::singleShot(0,this,[this]{refreshWalletLabel();if(coinBox->currentIndex()==0&&kn::needsSetup(host->text().toStdString(),worker->text().toStdString()))runSetupDialog();});refreshLifetimeLabel();refreshGpu();refreshFinance(0);if(pools.empty()){kn::PoolProfile p;p.name="Pool 1";p.host=host->text().toStdString();p.port=port->value();p.tls=tls->isChecked();p.worker=worker->text().toStdString();pools={p};refreshPoolBox("Pool 1");}}
 ~Window(){if(xmrInitThread.joinable())xmrInitThread.join();if(lhmReply){lhmReply->disconnect(this);lhmReply->abort();lhmReply=nullptr;}gpuCancel=true;if(gpuThread.joinable())gpuThread.join();if(gpuSelfTestThread.joinable())gpuSelfTestThread.join();gpuSensor.disconnect(this);if(gpuSensor.state()!=QProcess::NotRunning){gpuSensor.kill();gpuSensor.waitForFinished(1000);}if(benchmarkThread.joinable())benchmarkThread.join();thermalTimer.stop();sensor.disconnect(this);if(sensor.state()!=QProcess::NotRunning){sensor.kill();sensor.waitForFinished(1000);}requested=false;retry.stop();retryXelis.stop();halt();haltXelis();sock.disconnect(this);sock.abort();sock2.disconnect(this);sock2.abort();}
};
int main(int argc,char**argv){QApplication app(argc,argv);QCoreApplication::setOrganizationName("KN");QCoreApplication::setApplicationName("KNMiner");QCoreApplication::setApplicationVersion(kn::kAppVersion);Window w;w.show();return app.exec();}
