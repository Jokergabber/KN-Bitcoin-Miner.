#include "target.h"
#include "thermal.h"
#include "mining_logic.h"
#include "app_logic.h"
#include "stats_logic.h"
#include "qa_logic.h"
#include "wallet_logic.h"
#include "lhm_logic.h"
#include "stratum_logic.h"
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
 const kn::HashrateHistory* history=nullptr;
public: explicit HistoryGraph(QWidget*parent=nullptr):QWidget(parent){setMinimumHeight(90);}
 void setHistory(const kn::HashrateHistory*h){history=h;update();}
protected: void paintEvent(QPaintEvent*)override{QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);QRectF area=rect().adjusted(8,8,-8,-18);painter.setPen(QColor("#8a94a6"));painter.drawRect(area);painter.setPen(QColor("#eeeeee"));if(!history||history->size()<2){painter.drawText(rect(),Qt::AlignCenter,"Hashrate-Verlauf: noch keine Daten (startet mit dem Mining)");return;}double maxV=qMax(0.0001,history->maxValue());auto values=history->values();QPolygonF line;for(size_t i=0;i<values.size();++i){double x=area.left()+area.width()*double(i)/double(values.size()-1);double y=area.bottom()-area.height()*(values[i]/maxV);line<<QPointF(x,y);}painter.setPen(QPen(QColor("#4fc3f7"),2));painter.drawPolyline(line);painter.setPen(QColor("#eeeeee"));painter.drawText(QPointF(8,height()-4),QString("Hashrate-Verlauf (MH/s), max %1, aktuell %2").arg(maxV,0,'f',4).arg(history->latest(),0,'f',4));}
};
class Window: public QWidget {
 QLineEdit *host=new QLineEdit,*worker=new QLineEdit,*pass=new QLineEdit("x"); QSpinBox *port=new QSpinBox,*threads=new QSpinBox; QCheckBox *tls=new QCheckBox("TLS"); QLabel *status=new QLabel("Offline"),*rate=new QLabel("0 MH/s"),*statsLabel=new QLabel("Akzeptiert: 0 | Abgelehnt: 0 | Veraltet: 0"); QPlainTextEdit *log=new QPlainTextEdit; QPushButton *start=new QPushButton("Mining starten"),*stop=new QPushButton("Stoppen"); QSslSocket sock; QTimer timer,retry,thermalTimer; QProcess sensor; QElapsedTimer sampleAge; double temperature=-1; QLabel *tempLabel=new QLabel("Sensor wird gesucht"); QSpinBox *tempLimit=new QSpinBox; bool requested=false; int attempts=0; QComboBox *profile=new QComboBox; QCheckBox *reconnect=new QCheckBox("Automatisch erneut verbinden"); QDoubleSpinBox *watts=new QDoubleSpinBox,*price=new QDoubleSpinBox; QLabel *cost=new QLabel; QByteArray en1; int enSize=0; kn::Session session; double difficulty=1; QJsonArray job; std::atomic<bool> cancel{true}; std::atomic<quint64> hashes{0}; std::vector<std::thread> pool; quint64 generation=0; int seq=10; kn::MiningStats stats; QElapsedTimer miningClock; QSet<int> pending; QComboBox *poolBox=new QComboBox; QPushButton *addPool=new QPushButton("Pool hinzufügen"),*removePool=new QPushButton("Pool entfernen"); QLabel *activePoolLabel=new QLabel("Aktiver Pool: –"); QSpinBox *failoverReturn=new QSpinBox; std::vector<kn::PoolProfile> pools; kn::PoolFailover failover; QTimer connectTimer,returnTimer; bool intentionalSwitch=false; bool lostHandled=false; QLabel *cpuLabel=new QLabel,*dashboardLabel=new QLabel("Hashrate aktuell/Ø/max: –"),*configLabel=new QLabel,*etaLabel=new QLabel; QElapsedTimer rateClock; qint64 lastRateMs=0; int activeThreads=0; QPushButton *benchmarkButton=new QPushButton("Benchmark starten (lokal, kein Mining)"); QLabel *benchmarkLabel=new QLabel("Benchmark: noch keiner"); QSpinBox *cpuLimit=new QSpinBox; kn::CpuInfo cpuInfo=kn::detectCpu(); std::atomic<int> dutyPercent{100}; double maxRate=0; bool benchmarkRunning=false; double benchmarkMhps=0; int benchmarkThreadsSaved=0; QLabel *gpuLabel=new QLabel("GPU: wird gesucht …"),*gpuStatusLabel=new QLabel,*financeLabel=new QLabel,*lifetimeLabel=new QLabel; QCheckBox *gpuCheck=new QCheckBox("GPU-Mining aktivieren (experimentell, Standard: aus)"); QSpinBox *gpuTempLimit=new QSpinBox,*gpuLoad=new QSpinBox; QPushButton *gpuSelfTestButton=new QPushButton("GPU-Selbsttest starten (lokal, kein Mining)"),*exportCsvButton=new QPushButton("Statistik als CSV exportieren"),*exportJsonButton=new QPushButton("Statistik als JSON exportieren"); kn::OpenClRuntime gpuRuntime; std::vector<kn::GpuDeviceInfo> gpuDevices; int gpuSelected=-1; bool gpuSelfTestPassed=false; kn::HashrateHistory history{180}; HistoryGraph *graph=new HistoryGraph; QDoubleSpinBox *difficultyInput=new QDoubleSpinBox,*rewardInput=new QDoubleSpinBox,*btcPriceInput=new QDoubleSpinBox; kn::LifetimeStats lifetime; kn::SessionSnapshot sessionSnapshot; int tickCount=0; std::thread gpuSelfTestThread; std::thread benchmarkThread; kn::LineBuffer lineBuffer; QPushButton *exportSettingsButton=new QPushButton("Einstellungen exportieren (ohne Passwort)"),*importSettingsButton=new QPushButton("Einstellungen importieren"),*resetSettingsButton=new QPushButton("Standardwerte wiederherstellen"); QLabel *versionLabel=new QLabel; QLabel *walletLabel=new QLabel; QPushButton *setupButton=new QPushButton("Ersteinrichtung: Pool und Wallet einrichten"); QProcess gpuSensor; QElapsedTimer gpuSampleAge; double gpuTemperature=-1; std::thread gpuThread; std::atomic<bool> gpuCancel{true}; std::atomic<int> gpuDecisionSnapshot{static_cast<int>(kn::GpuDecision::Disabled)}; QNetworkAccessManager lhmNet; QNetworkReply *lhmReply=nullptr; QLineEdit *lhmHostEdit=new QLineEdit("localhost"),*cpuSensorEdit=new QLineEdit,*gpuSensorEdit=new QLineEdit; QSpinBox *lhmPortEdit=new QSpinBox; QLabel *sensorInfoLabel=new QLabel("Temperatursensor: wird gesucht …"); QPushButton *sensorTestButton=new QPushButton("Sensor-Verbindung testen (LibreHardwareMonitor data.json)"); QString cpuSensorName,gpuSensorName,sensorSource,sensorProblem="noch kein Messwert"; QCheckBox *stratumDebugCheck=new QCheckBox("Stratum-Debug ins Log (Passwort/Worker werden maskiert)"); QPushButton *sensorListButton=new QPushButton("Alle Temperatursensoren ins Log schreiben"); QString lastSensorList; int subscribeFailures=0;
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
 void closeMining(){if(requested){accumulateLifetime();saveLifetime();}requested=false;retry.stop();connectTimer.stop();returnTimer.stop();halt();intentionalSwitch=true;sock.abort();session.reset();en1.clear();enSize=0;job={};pending.clear();status->setText("Offline");activePoolLabel->setText("Aktiver Pool: –");start->setEnabled(true);}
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
 void connectPool(){if(!requested)return;if(!safe()){checkThermal();return;}intentionalSwitch=false;lostHandled=false;lineBuffer.reset();difficulty=1;if(failover.current())applyPool(*failover.current());status->setText("Verbinde...");logLine(QString("Verbinde zu Pool %1:%2 (%3, Stratum V1) …").arg(host->text()).arg(port->value()).arg(tls->isChecked()?"TLS":"TCP ohne TLS"));connectTimer.start(15000);if(tls->isChecked())sock.connectToHostEncrypted(host->text(),port->value());else sock.connectToHost(host->text(),port->value());}
 void lost(){if(intentionalSwitch){intentionalSwitch=false;return;}if(lostHandled)return;lostHandled=true;if(requested)failoverToNext(kn::PoolFailure::Disconnected);else{halt();session.reset();pending.clear();start->setEnabled(true);status->setText("Offline");}}

 // Etappe 9: Wallet-/Worker-Pruefung in der GUI. Private Schluessel und
 // ungueltige (walletfoermige) Adressen blockieren den Start; ein reines
 // Pool-Konto (account.worker) ist erlaubt, wird aber klar markiert.
 void refreshWalletLabel(){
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
 void refreshFinance(double currentMhps){double day=kn::electricityCostPerDayEur(watts->value(),price->value());double month=kn::electricityCostPerMonthEur(watts->value(),price->value());QString text=QString("Stromkosten (aus deinen Angaben Leistung × Preis): %1 EUR/Tag, %2 EUR/Monat (Monat = 365,25/12 Tage). ").arg(day,0,'f',2).arg(month,0,'f',2);double basis=currentMhps>0?currentMhps:benchmarkMhps;auto est=kn::theoreticalYield(basis,difficultyInput->value(),rewardInput->value(),btcPriceInput->value(),day);if(!est.valid)text+="Theoretische Ertragsschätzung: nicht möglich – Netzwerk-Difficulty eintragen (0 = unbekannt) und Hashrate/Benchmark nötig. Ohne diese Werte wird nichts geschätzt.";else{text+=QString("Theoretische Schätzung (keine Zusage, vor Poolgebühren/Glück/Kursschwankungen): ca. %1 BTC/Tag, %2 BTC/Monat bei %3 MH/s, Difficulty %4 und %5 BTC Blockbelohnung.").arg(est.btcPerDay,0,'g',6).arg(est.btcPerMonth,0,'g',6).arg(basis,0,'f',4).arg(difficultyInput->value(),0,'g',6).arg(rewardInput->value(),0,'f',6);if(est.eurPerDayGross>=0)text+=QString(" Brutto ca. %1 EUR/Tag, nach Stromkosten ca. %2 EUR/Tag (nur Schätzung, kein Gewinnversprechen).").arg(est.eurPerDayGross,0,'f',4).arg(est.eurPerDayNet,0,'f',4);else text+=" Für eine EUR-Schätzung zusätzlich den BTC-Preis eintragen (0 = unbekannt).";}financeLabel->setText(text);financeLabel->setWordWrap(true);}
 void refreshGpuStatus(){auto decision=currentGpuDecision();gpuDecisionSnapshot=static_cast<int>(decision);if(decision!=kn::GpuDecision::Allowed)gpuCancel=true;gpuStatusLabel->setText(QString("GPU-Status: %1%2. GPU-Shares laufen nur nach bestandenem Selbsttest, mit frischem Temperaturwert und expliziter Aktivierung über dieselben Submit-Guards wie die CPU; sonst bleibt die GPU aus und die CPU ist der Fallback. Auf echter GPU-Hardware noch ungetestet.").arg(QString::fromUtf8(kn::gpuDecisionText(decision))).arg(gpuTemperature>=0?QString(" (GPU: %1 °C%2)").arg(fmtTemp(gpuTemperature),gpuSensorName.isEmpty()?QString():QString(", Sensor: %1").arg(gpuSensorName)):QString()));gpuStatusLabel->setWordWrap(true);}
 void refreshGpu(){auto enumeration=gpuRuntime.enumerate();gpuDevices=enumeration.devices;gpuSelected=kn::selectGpuDevice(gpuDevices);if(gpuDevices.empty())gpuLabel->setText(QString("GPU: keine OpenCL-GPU erkannt%1 – CPU-Fallback aktiv.").arg(enumeration.error.empty()?QString():QString(" (%1)").arg(QString::fromStdString(enumeration.error))));else{QStringList parts;for(auto&d:gpuDevices)parts<<QString::fromStdString(kn::gpuSummary(d));gpuLabel->setText("GPU(s): "+parts.join(" | "));}gpuLabel->setWordWrap(true);gpuSelfTestButton->setEnabled(gpuSelected>=0);refreshGpuStatus();}
 void runGpuSelfTest(){if(gpuSelected<0)return;gpuSelfTestButton->setEnabled(false);gpuStatusLabel->setText("GPU-Selbsttest läuft (Kernel wird auf der GPU kompiliert und gegen die Referenz geprüft, kein Mining) …");int index=gpuSelected;if(gpuSelfTestThread.joinable())gpuSelfTestThread.join();gpuSelfTestThread=std::thread([this,index]{std::string detail;bool ok=gpuRuntime.selfTest(index,detail);QMetaObject::invokeMethod(this,[this,ok,detail]{gpuSelfTestPassed=ok;gpuSelfTestButton->setEnabled(gpuSelected>=0);logLine(QString::fromStdString(detail));refreshGpuStatus();},Qt::QueuedConnection);});}
 void exportStats(bool json){if(requested)accumulateLifetime();QString path=QFileDialog::getSaveFileName(this,json?"Statistik als JSON exportieren":"Statistik als CSV exportieren",json?"knminer-statistik.json":"knminer-statistik.csv",json?"JSON (*.json)":"CSV (*.csv)");if(path.isEmpty())return;QFile f(path);if(f.open(QIODevice::WriteOnly|QIODevice::Text)){f.write(QByteArray::fromStdString(json?kn::exportLifetimeJson(lifetime):kn::exportLifetimeCsv(lifetime)));logLine("Statistik exportiert: "+path);}else logLine("Statistik-Export fehlgeschlagen: "+path);}
 void runBenchmark(){if(requested||benchmarkRunning)return;if(benchmarkThread.joinable())benchmarkThread.join();benchmarkRunning=true;benchmarkButton->setEnabled(false);start->setEnabled(false);benchmarkLabel->setText("Benchmark läuft (lokal, kein Mining, kein Pool)…");int selected=threads->value();benchmarkThread=std::thread([this,selected]{std::vector<kn::BenchmarkResult> results;std::vector<int> configs={1};if(selected>1)configs.push_back(selected);for(int n:configs){std::atomic<quint64> counted{0};auto t0=std::chrono::steady_clock::now();auto deadline=t0+std::chrono::seconds(2);std::vector<std::thread> workers;for(int k=0;k<n;++k)workers.emplace_back([&]{unsigned char header[80]={};unsigned char target[32]={};for(int i=0;i<76;++i)header[i]=static_cast<unsigned char>(i*37+11);uint32_t out[16];uint32_t nonce=uint32_t(k)*1000000u;while(std::chrono::steady_clock::now()<deadline){uint32_t scanned=0;scan_counted(header,target,nonce,8192,out,16,&scanned);counted+=scanned;nonce+=8192;}});for(auto&w:workers)w.join();double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();results.push_back({n,counted.load(),secs});}QMetaObject::invokeMethod(this,[this,results]{benchmarkRunning=false;benchmarkButton->setEnabled(true);start->setEnabled(true);QStringList parts;for(auto&r:results)parts<<QString("%1 Thread(s): %2 MH/s").arg(r.threads).arg(r.mhPerSec(),0,'f',4);QString text="Benchmark gemessen auf diesem Rechner: "+parts.join(" | ");if(results.size()==2)text+=QString(" | Skalierung: %1").arg(kn::scalingEfficiency(results[0],results[1]),0,'f',2);benchmarkLabel->setText(text);logLine(text+" (lokaler Benchmark, kein Mining)");if(auto*best=kn::bestBenchmark(results)){benchmarkMhps=best->mhPerSec();benchmarkThreadsSaved=best->threads;kn::recordBenchmarkBest(lifetime,benchmarkMhps,benchmarkThreadsSaved);saveLifetime();refreshLifetimeLabel();saveSettings();refreshFinance(0);}},Qt::QueuedConnection);});}
 QString settingsPath(){auto dir=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(dir);return dir+"/settings.txt";}
 kn::Settings currentSettings(){syncFieldsToSelected();kn::Settings s;s.pools=pools;s.activePoolName=poolBox->currentText().toStdString();s.failoverReturnMinutes=failoverReturn->value();s.host=host->text().toStdString();s.port=port->value();s.worker=worker->text().toStdString();s.threads=threads->value();s.profile=profile->currentIndex();s.tls=tls->isChecked();s.reconnect=reconnect->isChecked();s.tempLimitC=tempLimit->value();s.watts=watts->value();s.priceEurPerKwh=price->value();s.cpuLimitPercent=cpuLimit->value();s.benchmarkMhPerSec=benchmarkMhps;s.benchmarkThreads=benchmarkThreadsSaved;s.gpuEnabled=gpuCheck->isChecked();s.gpuTempLimitC=gpuTempLimit->value();s.gpuLoadPercent=gpuLoad->value();s.networkDifficulty=difficultyInput->value();s.blockRewardBtc=rewardInput->value();s.btcPriceEur=btcPriceInput->value();s.lhmHost=lhmHostEdit->text().trimmed().toStdString();s.lhmPort=lhmPortEdit->value();s.cpuSensorId=cpuSensorEdit->text().trimmed().toStdString();s.gpuSensorId=gpuSensorEdit->text().trimmed().toStdString();s.stratumDebug=stratumDebugCheck->isChecked();return kn::sanitized(s,threads->maximum());}
 void saveSettings(){QFile f(settingsPath());if(f.open(QIODevice::WriteOnly|QIODevice::Text))f.write(QByteArray::fromStdString(kn::serializeSettings(currentSettings())));}
 void applySettings(const kn::Settings&s){pools=s.pools;refreshPoolBox(QString::fromStdString(s.activePoolName));host->setText(QString::fromStdString(s.host));port->setValue(s.port);worker->setText(QString::fromStdString(s.worker));failoverReturn->setValue(s.failoverReturnMinutes);{QSignalBlocker block(profile);profile->setCurrentIndex(s.profile);}threads->setValue(s.threads);tls->setChecked(s.tls);reconnect->setChecked(s.reconnect);tempLimit->setValue(s.tempLimitC);watts->setValue(s.watts);price->setValue(s.priceEurPerKwh);cpuLimit->setValue(s.cpuLimitPercent);benchmarkMhps=s.benchmarkMhPerSec;benchmarkThreadsSaved=s.benchmarkThreads;gpuCheck->setChecked(s.gpuEnabled);gpuTempLimit->setValue(s.gpuTempLimitC);gpuLoad->setValue(s.gpuLoadPercent);difficultyInput->setValue(s.networkDifficulty);rewardInput->setValue(s.blockRewardBtc);btcPriceInput->setValue(s.btcPriceEur);lhmHostEdit->setText(QString::fromStdString(s.lhmHost));lhmPortEdit->setValue(s.lhmPort);cpuSensorEdit->setText(QString::fromStdString(s.cpuSensorId));gpuSensorEdit->setText(QString::fromStdString(s.gpuSensorId));stratumDebugCheck->setChecked(s.stratumDebug);if(pools.empty()){kn::PoolProfile p;p.name="Pool 1";p.host=s.host;p.port=s.port;p.tls=s.tls;p.worker=s.worker;pools={p};refreshPoolBox("Pool 1");}refreshGpuStatus();refreshFinance(0);}
 void loadSettings(){QFile f(settingsPath());if(!f.open(QIODevice::ReadOnly|QIODevice::Text))return;if(f.size()>qint64(kn::kMaxSettingsBytes)){logLine("Einstellungsdatei zu gross, Standardwerte werden verwendet.");return;}auto s=kn::parseSettings(QString::fromUtf8(f.readAll()).toStdString(),threads->maximum());applySettings(s);if(benchmarkMhps>0){kn::recordBenchmarkBest(lifetime,benchmarkMhps,benchmarkThreadsSaved);benchmarkLabel->setText(QString("Benchmark (gespeichert): %1 MH/s mit %2 Threads").arg(benchmarkMhps,0,'f',4).arg(benchmarkThreadsSaved));}}
 void exportSettingsGui(){QString path=QFileDialog::getSaveFileName(this,"Einstellungen exportieren (ohne Passwort)","knminer-einstellungen.txt","Text (*.txt)");if(path.isEmpty())return;QFile f(path);if(f.open(QIODevice::WriteOnly|QIODevice::Text)){f.write(QByteArray::fromStdString(kn::exportSettings(currentSettings(),threads->maximum())));logLine("Einstellungen exportiert (ohne Passwort): "+path);}else logLine("Einstellungs-Export fehlgeschlagen: "+path);}
 void importSettingsGui(){if(requested){logLine("Import nur im gestoppten Zustand moeglich.");return;}QString path=QFileDialog::getOpenFileName(this,"Einstellungen importieren","","Text (*.txt);;Alle Dateien (*)");if(path.isEmpty())return;QFile f(path);if(!f.open(QIODevice::ReadOnly|QIODevice::Text)){logLine("Import-Datei konnte nicht gelesen werden: "+path);return;}QByteArray data=f.read(qint64(kn::kMaxSettingsBytes)+1);kn::Settings imported;std::string error;if(!kn::importSettings(data.toStdString(),threads->maximum(),imported,error)){logLine("Import abgelehnt: "+QString::fromStdString(error));return;}applySettings(imported);saveSettings();logLine("Einstellungen importiert (Passwort unverändert, wird nie importiert): "+path);}
 void resetSettingsGui(){if(requested){logLine("Standardwerte nur im gestoppten Zustand moeglich.");return;}applySettings(kn::defaultSettings(threads->maximum()));pass->setText("x");saveSettings();logLine("Standardwerte wiederhergestellt (GPU aus, Passwort zurueckgesetzt).");}
 void closeEvent(QCloseEvent*event)override{if(requested)accumulateLifetime();saveLifetime();saveSettings();QWidget::closeEvent(event);}
public: Window(){setWindowTitle(QString("KN Bitcoin Miner %1 – C++").arg(kn::kAppVersionLabel));versionLabel->setText(QString("Version %1 | Fehlerlog: %2 (rotierend, ohne Passwort)").arg(kn::kAppVersionLabel,logPath()));versionLabel->setWordWrap(true);log->setMaximumBlockCount(500);sock.setPeerVerifyMode(QSslSocket::VerifyPeer);{QSslConfiguration cfg=QSslConfiguration::defaultConfiguration();cfg.setProtocol(QSsl::TlsV1_2OrLater);sock.setSslConfiguration(cfg);};resize(760,780);setStyleSheet("QWidget{background:#20242b;color:#eeeeee;} QLineEdit,QSpinBox,QPlainTextEdit,QPushButton,QComboBox{background:#343b45;padding:5px;}");auto content=new QWidget;auto l=new QVBoxLayout(content);auto scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setWidget(content);auto outer=new QVBoxLayout(this);outer->addWidget(scroll);auto f=new QFormLayout;port->setRange(1,65535);port->setValue(3333);threads->setRange(1,qMax(1,QThread::idealThreadCount()));threads->setValue(1);pass->setEchoMode(QLineEdit::Password);f->addRow("Pool-Profil",poolBox);auto poolButtons=new QHBoxLayout;poolButtons->addWidget(addPool);poolButtons->addWidget(removePool);f->addRow(poolButtons);f->addRow(activePoolLabel);failoverReturn->setRange(0,1440);failoverReturn->setValue(10);f->addRow("Rückkehr zum Hauptpool (Min, 0 = nie)",failoverReturn);f->addRow("Pool-Host",host);f->addRow("Port",port);f->addRow("Worker / Wallet",worker);f->addRow(walletLabel);f->addRow(setupButton);connect(worker,&QLineEdit::textChanged,this,[this](const QString&){refreshWalletLabel();});connect(setupButton,&QPushButton::clicked,this,[this]{if(requested){logLine("Ersteinrichtung nur im gestoppten Zustand.");return;}runSetupDialog();});f->addRow("Passwort",pass);f->addRow("CPU-Threads",threads);f->addRow(tls);reconnect->setChecked(true);f->addRow(reconnect);profile->addItems({"Energiesparen","Ausgewogen","Leistung","Manuell"});f->addRow("Profil",profile);cpuLimit->setRange(10,100);cpuLimit->setValue(100);cpuLimit->setSuffix(" % CPU-Limit (manuell)");f->addRow(cpuLimit);connect(profile,&QComboBox::currentIndexChanged,this,[this](int i){auto plan=kn::profilePlan(i,threads->maximum(),threads->value(),cpuLimit->value());threads->setValue(plan.threads);if(i<3)cpuLimit->setValue(plan.dutyPercent);dutyPercent=plan.dutyPercent;});connect(cpuLimit,&QSpinBox::valueChanged,this,[this](int v){if(profile->currentIndex()==3)dutyPercent=v;});watts->setRange(0,1000);watts->setValue(35);price->setRange(0,5);price->setDecimals(3);price->setValue(0.35);f->addRow("Geschätzte Leistung (W)",watts);f->addRow("Strompreis (EUR/kWh)",price);f->addRow(cost);difficultyInput->setRange(0,1e15);difficultyInput->setDecimals(0);difficultyInput->setValue(0);f->addRow("Netzwerk-Difficulty (0 = unbekannt)",difficultyInput);rewardInput->setRange(0,50);rewardInput->setDecimals(6);rewardInput->setValue(3.125);f->addRow("Blockbelohnung (BTC, Annahme)",rewardInput);btcPriceInput->setRange(0,10000000);btcPriceInput->setDecimals(2);btcPriceInput->setValue(0);f->addRow("BTC-Preis (EUR, 0 = unbekannt)",btcPriceInput);f->addRow(financeLabel);connect(difficultyInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(rewardInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(btcPriceInput,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(watts,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(price,&QDoubleSpinBox::valueChanged,this,[this](double){refreshFinance(0);});connect(poolBox,&QComboBox::currentIndexChanged,this,[this](int i){if(i>=0&&i<int(pools.size()))applyPool(pools[size_t(i)]);});
connect(addPool,&QPushButton::clicked,this,[this]{syncFieldsToSelected();kn::PoolProfile p;p.name="Pool "+std::to_string(pools.size()+1);for(int n=1;;++n){bool taken=false;for(auto&q:pools)if(q.name==p.name)taken=true;if(!taken)break;p.name="Pool "+std::to_string(pools.size()+1+n);}p.host=host->text().toStdString();p.port=port->value();p.tls=tls->isChecked();p.worker=worker->text().toStdString();p.priority=int(pools.size())*10;pools.push_back(p);refreshPoolBox(QString::fromStdString(p.name));applyPool(p);saveSettings();});
connect(removePool,&QPushButton::clicked,this,[this]{int i=poolBox->currentIndex();if(i<0||pools.size()<=1)return;pools.erase(pools.begin()+i);refreshPoolBox(pools.empty()?QString():QString::fromStdString(pools.front().name));if(!pools.empty())applyPool(pools.front());saveSettings();});
connectTimer.setSingleShot(true);connect(&connectTimer,&QTimer::timeout,this,[this]{if(requested&&!session.authorized()){logLine("Pool-Timeout: keine Autorisierung innerhalb von 15 s.");failoverToNext(kn::PoolFailure::Timeout);}});
returnTimer.setSingleShot(true);connect(&returnTimer,&QTimer::timeout,this,[this]{if(requested&&failover.shouldReturnToPrimary(QDateTime::currentMSecsSinceEpoch())){logLine("Rückkehr zum Hauptpool.");failover.returnToPrimary(QDateTime::currentMSecsSinceEpoch());halt();session.reset();en1.clear();enSize=0;job={};pending.clear();intentionalSwitch=true;sock.abort();connectPool();}});
retry.setSingleShot(true);connect(&retry,&QTimer::timeout,this,[this]{connectPool();});l->addLayout(f);cpuLabel->setText(QString("CPU: %1 | %2 Kerne / %3 Threads | %4 | SHA-NI-Pfad: OpenSSL entscheidet (kein eigener Pfad)").arg(QString::fromStdString(cpuInfo.model.empty()?cpuInfo.vendor:cpuInfo.model)).arg(cpuInfo.physicalCores>0?QString::number(cpuInfo.physicalCores):QString("?")).arg(cpuInfo.logicalThreads).arg(QString::fromStdString(kn::featureSummary(cpuInfo.features))));cpuLabel->setWordWrap(true);l->addWidget(cpuLabel);auto dash=new QGroupBox("Dashboard");auto dashLayout=new QVBoxLayout(dash);dashLayout->addWidget(dashboardLabel);configLabel->setWordWrap(true);dashLayout->addWidget(configLabel);etaLabel->setWordWrap(true);dashLayout->addWidget(etaLabel);dashLayout->addWidget(status);dashLayout->addWidget(rate);dashLayout->addWidget(statsLabel);dashLayout->addWidget(graph);graph->setHistory(&history);dashLayout->addWidget(lifetimeLabel);auto exportButtons=new QHBoxLayout;exportButtons->addWidget(exportCsvButton);exportButtons->addWidget(exportJsonButton);dashLayout->addLayout(exportButtons);auto settingsButtons=new QHBoxLayout;settingsButtons->addWidget(exportSettingsButton);settingsButtons->addWidget(importSettingsButton);settingsButtons->addWidget(resetSettingsButton);dashLayout->addLayout(settingsButtons);dashLayout->addWidget(versionLabel);connect(exportSettingsButton,&QPushButton::clicked,this,[this]{exportSettingsGui();});connect(importSettingsButton,&QPushButton::clicked,this,[this]{importSettingsGui();});connect(resetSettingsButton,&QPushButton::clicked,this,[this]{resetSettingsGui();});connect(exportCsvButton,&QPushButton::clicked,this,[this]{exportStats(false);});connect(exportJsonButton,&QPushButton::clicked,this,[this]{exportStats(true);});l->addWidget(dash);auto gpuBox=new QGroupBox("GPU / OpenCL (experimentell)");auto gpuLayout=new QVBoxLayout(gpuBox);gpuLayout->addWidget(gpuLabel);gpuLayout->addWidget(gpuCheck);gpuTempLimit->setRange(40,110);gpuTempLimit->setValue(80);gpuTempLimit->setSuffix(" °C GPU-Stopp");gpuLayout->addWidget(gpuTempLimit);gpuLoad->setRange(10,100);gpuLoad->setValue(100);gpuLoad->setSuffix(" % GPU-Lastlimit");gpuLayout->addWidget(gpuLoad);gpuLayout->addWidget(gpuSelfTestButton);gpuLayout->addWidget(gpuStatusLabel);l->addWidget(gpuBox);connect(gpuCheck,&QCheckBox::toggled,this,[this](bool){refreshGpuStatus();saveSettings();});connect(gpuTempLimit,&QSpinBox::valueChanged,this,[this](int){refreshGpuStatus();});connect(gpuSelfTestButton,&QPushButton::clicked,this,[this]{runGpuSelfTest();});l->addWidget(benchmarkButton);l->addWidget(benchmarkLabel);connect(benchmarkButton,&QPushButton::clicked,this,[this]{runBenchmark();});tempLimit->setRange(60,90);tempLimit->setValue(80);f->addRow("Temperatur-Stopp (°C)",tempLimit);lhmPortEdit->setRange(1,65535);lhmPortEdit->setValue(8085);lhmPortEdit->setSuffix(" (Standard: 8085)");lhmPortEdit->setToolTip("Port des LibreHardwareMonitor-Webservers. Standard ist 8085. Das Mausrad ändert diesen Wert nicht mehr; nur Klick/Tastatur.");f->addRow("LibreHardwareMonitor-Host (data.json)",lhmHostEdit);f->addRow("LibreHardwareMonitor-Port",lhmPortEdit);cpuSensorEdit->setPlaceholderText("leer = automatisch, z. B. /amdcpu/0/temperature/2");gpuSensorEdit->setPlaceholderText("leer = automatisch");f->addRow("CPU-Sensor-ID (optional)",cpuSensorEdit);f->addRow("GPU-Sensor-ID (optional)",gpuSensorEdit);l->addWidget(tempLabel);sensorInfoLabel->setWordWrap(true);l->addWidget(sensorInfoLabel);l->addWidget(sensorTestButton);l->addWidget(sensorListButton);l->addWidget(stratumDebugCheck);connect(stratumDebugCheck,&QCheckBox::toggled,this,[this](bool on){saveSettings();logLine(on?"Stratum-Debug an: ein-/ausgehende Pool-Nachrichten werden maskiert protokolliert (kein Passwort).":"Stratum-Debug aus.");});connect(sensorListButton,&QPushButton::clicked,this,[this]{lastSensorList.clear();logLine("Sensorliste wird beim nächsten data.json-Abruf ins Log geschrieben …");pollSensor();});auto sensorChanged=[this]{saveSettings();pollSensor();};connect(lhmHostEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(cpuSensorEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(gpuSensorEdit,&QLineEdit::editingFinished,this,sensorChanged);connect(lhmPortEdit,&QSpinBox::editingFinished,this,sensorChanged);connect(sensorTestButton,&QPushButton::clicked,this,[this]{saveSettings();logLine(QString("Sensor-Verbindungstest: http://%1:%2/data.json").arg(lhmHostEdit->text()).arg(lhmPortEdit->value()));pollSensor();});connect(&sensor,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus st){bool ok=false;double v=QString::fromUtf8(sensor.readAllStandardOutput().left(1024)).trimmed().toDouble(&ok);if(ok&&code==0&&st==QProcess::NormalExit&&kn::plausibleTemperatureC(v)){temperature=v;cpuSensorName="WMI-Sensor (Maximum)";sensorSource="WMI-Fallback";sampleAge.restart();sensorProblem="Messwert frisch (WMI-Fallback)";}checkThermal();});connect(&gpuSensor,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus st){bool ok=false;double v=QString::fromUtf8(gpuSensor.readAllStandardOutput().left(1024)).trimmed().toDouble(&ok);if(ok&&code==0&&st==QProcess::NormalExit&&kn::plausibleTemperatureC(v)){gpuTemperature=v;gpuSensorName="WMI-Sensor (Maximum)";gpuSampleAge.restart();}refreshGpuStatus();});connect(&thermalTimer,&QTimer::timeout,this,[this]{pollSensor();});thermalTimer.start(3000);pollSensor();l->addWidget(start);l->addWidget(stop);log->setReadOnly(true);l->addWidget(log);connect(start,&QPushButton::clicked,this,[this]{if(host->text().isEmpty()||worker->text().isEmpty()){runSetupDialog();return;}if(!walletStartAllowed())return;if(QMessageBox::question(this,"Mining wirklich starten?",QString("Pool: %1:%2%3\nWorker: %4\nStromkosten (deine Angaben): %5 EUR/Tag\n\nMining startet nur mit dieser Bestätigung und nie automatisch. CPU/GPU-Mining ist gegenüber ASICs wirtschaftlich weit unterlegen – keine Gewinnzusage. Temperaturgrenzen bleiben aktiv.\n\nJetzt verbinden und minen?").arg(host->text()).arg(port->value()).arg(tls->isChecked()?", TLS":"").arg(worker->text()).arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;if(!safe()){logLine("Mining blockiert: kein sicherer CPU-Temperaturwert.");return;}saveSettings();rebuildFailover();if(!failover.current()){logLine("Kein aktivierter Pool konfiguriert.");return;}stats.reset();sessionSnapshot={};history.clear();graph->update();maxRate=0;miningClock.restart();++lifetime.sessions;saveLifetime();refreshLifetimeLabel();start->setEnabled(false);requested=true;attempts=0;connectPool();});connect(stop,&QPushButton::clicked,this,[this]{closeMining();});auto hello=[this]{if(session.onConnected())send("mining.subscribe",{"KNMiner/1.0.1"},1);};connect(&sock,&QSslSocket::encrypted,this,hello);connect(&sock,&QSslSocket::connected,this,[this,hello]{if(!tls->isChecked())hello();});connect(&sock,&QSslSocket::readyRead,this,[this]{read();});connect(&sock,&QSslSocket::disconnected,this,[this]{lost();});connect(&sock,&QSslSocket::sslErrors,this,[this](const QList<QSslError>&errors){for(const auto&e:errors)logLine("TLS-Fehler (Zertifikat wird nicht ignoriert): "+e.errorString());sock.abort();lost();});connect(&sock,&QSslSocket::errorOccurred,this,[this](auto){logLine(sock.errorString());if(sock.state()!=QAbstractSocket::UnconnectedState)sock.abort();lost();});connect(&timer,&QTimer::timeout,this,[this]{cost->setText(QString("Stromkosten bei Dauerbetrieb: %1 EUR/Tag, %2 EUR/Monat").arg(kn::electricityCostPerDayEur(watts->value(),price->value()),0,'f',2).arg(kn::electricityCostPerMonthEur(watts->value(),price->value()),0,'f',2));quint64 h=hashes.exchange(0);stats.totalHashes+=h;qint64 nowMs=rateClock.isValid()?rateClock.elapsed():0;double intervalSec=lastRateMs>0?double(nowMs-lastRateMs)/1000.0:1.0;lastRateMs=nowMs;if(intervalSec<=0)intervalSec=1.0;double current=double(h)/intervalSec/1e6;if(requested)maxRate=qMax(maxRate,current);rate->setText(QString::number(current,'f',4)+" MH/s (ca.)");double elapsed=miningClock.isValid()?miningClock.elapsed()/1000.0:0;dashboardLabel->setText(QString("Hashrate aktuell/Ø/max: %1 / %2 / %3 MH/s | CPU-Limit aktiv: %4 %").arg(current,0,'f',4).arg(stats.averageMhPerSec(elapsed),0,'f',4).arg(maxRate,0,'f',4).arg(dutyPercent.load()));{int shownThreads=requested&&activeThreads>0?activeThreads:threads->value();double expected=kn::expectedMhPerSec(benchmarkMhps,benchmarkThreadsSaved,shownThreads,dutyPercent.load());configLabel->setText(QString("Aktive Konfiguration: %1 Thread(s), %2%3").arg(shownThreads).arg(QString::fromStdString(kn::dutyExplanation(profile->currentIndex(),baseDuty(),dutyPercent.load()))).arg(expected>0?QString(" | aus Benchmark erwartet: ca. %1 MH/s (Benchmark %2 MH/s mit %3 Threads, ohne Limit)").arg(expected,0,'f',4).arg(benchmarkMhps,0,'f',4).arg(benchmarkThreadsSaved):QString(" | kein Benchmark gespeichert")));double etaRate=stats.averageMhPerSec(elapsed)>0?stats.averageMhPerSec(elapsed):expected;if(requested&&difficulty>0&&etaRate>0){QString eta=QString("Pool-Difficulty %1: erwartete Zeit bis zu einer Share (statistischer Mittelwert, keine Zusage): %2 bei %3 MH/s. Eingereicht ist nicht akzeptiert – erst die Pool-Bestätigung zählt.").arg(difficulty,0,'g',10).arg(QString::fromStdString(kn::formatShareEta(difficulty,etaRate))).arg(etaRate,0,'f',4);if(kn::shareEtaUnrealistic(difficulty,etaRate))eta+=" WARNUNG: Das ist für diese Hashrate unrealistisch. Prüfe beim Pool, ob Vardiff die Difficulty senkt oder ob es einen Port für niedrige Difficulty gibt; sonst kommt praktisch nie eine Share zustande.";etaLabel->setText(eta);}else etaLabel->setText("Pool-Difficulty/Share-Erwartung: erscheint nach dem Verbinden (Difficulty x 2^32 / Hashrate).");}if(requested){history.push(elapsed,current);graph->update();accumulateLifetime();if(++tickCount%10==0)saveLifetime();refreshFinance(stats.averageMhPerSec(elapsed));}statsLabel->setText(QString("Eingereicht: %1 | Akzeptiert (Pool): %2 | Abgelehnt: %3 | Veraltet/verworfen: %4 | Ø %5 MH/s | Laufzeit: %6 s").arg(stats.submitted).arg(stats.accepted).arg(stats.rejected).arg(stats.stale).arg(stats.averageMhPerSec(elapsed),0,'f',4).arg(qint64(elapsed)));});timer.start(1000);rateClock.start();{auto*guard=new WheelGuard(this);for(auto*w:findChildren<QAbstractSpinBox*>()){w->installEventFilter(guard);w->setFocusPolicy(Qt::StrongFocus);}for(auto*w:findChildren<QComboBox*>()){w->installEventFilter(guard);w->setFocusPolicy(Qt::StrongFocus);}}loadLifetime();loadSettings();pollSensor();QTimer::singleShot(0,this,[this]{refreshWalletLabel();if(kn::needsSetup(host->text().toStdString(),worker->text().toStdString()))runSetupDialog();});refreshLifetimeLabel();refreshGpu();refreshFinance(0);if(pools.empty()){kn::PoolProfile p;p.name="Pool 1";p.host=host->text().toStdString();p.port=port->value();p.tls=tls->isChecked();p.worker=worker->text().toStdString();pools={p};refreshPoolBox("Pool 1");}}
 ~Window(){if(lhmReply){lhmReply->disconnect(this);lhmReply->abort();lhmReply=nullptr;}gpuCancel=true;if(gpuThread.joinable())gpuThread.join();if(gpuSelfTestThread.joinable())gpuSelfTestThread.join();gpuSensor.disconnect(this);if(gpuSensor.state()!=QProcess::NotRunning){gpuSensor.kill();gpuSensor.waitForFinished(1000);}if(benchmarkThread.joinable())benchmarkThread.join();thermalTimer.stop();sensor.disconnect(this);if(sensor.state()!=QProcess::NotRunning){sensor.kill();sensor.waitForFinished(1000);}requested=false;retry.stop();halt();sock.disconnect(this);sock.abort();}
};
int main(int argc,char**argv){QApplication app(argc,argv);QCoreApplication::setOrganizationName("KN");QCoreApplication::setApplicationName("KNMiner");QCoreApplication::setApplicationVersion(kn::kAppVersion);Window w;w.show();return app.exec();}
