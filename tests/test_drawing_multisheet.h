#pragma once
#include <QTabBar>
#include "../cad_document_read.h"
#include "fk_body_io.h"
#include "../cad_drawing_numbering.h"
#include <QComboBox>
#include <QLineEdit>
#include <QRegularExpression>
#include <QRadioButton>
#include <QChildEvent>
#include <QProgressDialog>
#include "fk_cancel.h"
namespace {
QByteArray drawingLegacyPatternCache(const DocumentState &state,const QByteArray &bytes){
 using namespace ForgeCad;
 const auto split=[](const QByteArray &file,qsizetype &offset,QByteArray &cache){
     QDataStream header(file);header.skipRawData(7);quint32 size=0;header>>size;offset=11+qsizetype(size);
     require(DocumentReadDetail::uncompress(file.mid(offset),256*1024*1024,cache,quint8(file[6])),"decompressione cache della fixture");
 };
 // Dal formato 26 gli stadi consumati di una parte si scrivono senza
 // geometria; una cache 15 li conteneva tutti, come ancora negli assiemi.
 // Si usano quei record con le impronte del documento di partenza.
 auto complete=state;complete.assemblyDocument=true;
 QByteArray full;clientOk(encodeDocument(complete,full));
 qsizetype offset=0,ignored=0;QByteArray cache,hashes;split(bytes,offset,hashes);split(full,ignored,cache);
 QByteArray sourceHash,payloadHash;
 {
     QDataStream original(hashes);original>>sourceHash>>payloadHash;
     QByteArray first,second;QDataStream records(cache);records>>first>>second;
     const auto recordOffset=records.device()->pos();
     QByteArray prefix;QDataStream out(&prefix,QIODevice::WriteOnly);out<<sourceHash<<payloadHash;
     cache.replace(0,recordOffset,prefix);
 }
 QDataStream input(cache);quint32 marker=0;input>>sourceHash>>payloadHash>>marker;
 const auto versionOffset = input.device()->pos();
 quint32 currentVersion = 0;
 input >> currentVersion;
 require(input.status() == QDataStream::Ok && currentVersion >= 15, "versione cache della fixture");
 if (currentVersion >= 19) {
     // Questa fixture contiene solo feature attive. Il formato 15 termina
     // prima del contatore dei risultati delle feature soppresse.
     quint32 suppressedCount = 0;
     QDataStream footer(cache.right(4));
     footer >> suppressedCount;
     require(footer.status() == QDataStream::Ok && suppressedCount == 0, "footer cache delle feature soppresse");
     cache.chop(4);
 }
 QByteArray oldVersion;
 QDataStream version(&oldVersion, QIODevice::WriteOnly);
 version << quint32(15);
 cache.replace(versionOffset, 4, oldVersion);
 return bytes.left(offset)+DocumentReadDetail::compress(cache,quint8(bytes[6]));
}
void drawingPatternCacheIdentityReview(){
 using namespace ForgeCad;using namespace ForgeCad::Kernel;
 DocumentState source;auto base=clientModel().extrusions[0];base.featureId=901;base.modelBodyId=0;base.forgeBody.reset();base.cachedGeometry=false;
 auto tool=base;tool.featureId=902;tool.forgeBody.reset();tool.cachedGeometry=false;tool.primitive.origin[0]=6;tool.primitive.size[0]=8;
 ExtrusionObject united;united.featureId=903;united.operation=0;united.firstBody=0;united.secondBody=1;
 ExtrusionObject pattern;pattern.featureId=904;pattern.feature=BodyFeature::Pattern;pattern.firstBody=2;
 pattern.pattern.featureOnly=true;pattern.pattern.count=2;pattern.pattern.spacing=18;GeometryRef axis;axis.kind=2;axis.index=0;pattern.pattern.refs={axis};
 ExtrusionObject scale;scale.featureId=905;scale.feature=BodyFeature::Scale;scale.firstBody=3;scale.scaleFactor=1.1;
 auto independent=tool;independent.featureId=906;independent.primitive.origin[0]=80;
 source.extrusions={base,tool,united,pattern,scale,independent};
 DrawingEditorModel initial;clientOk(prepareDrawingEditorModel(source,initial));
 for(const auto &feature:source.extrusions)require(feature.forgeBody&&feature.error.isEmpty(),"geometria della fixture cache disponibile");
 const auto geometry=writeBodyBinary(*source.extrusions[4].forgeBody);
 const auto names=elementNamesOf(*source.extrusions[4].forgeBody);
 QByteArray bytes;clientOk(encodeDocument(source,bytes));
 DocumentState old;clientOk(decodeDocument(drawingLegacyPatternCache(source,bytes),old));
 require(old.extrusions[0].forgeBody&&old.extrusions[1].forgeBody&&old.extrusions[2].forgeBody&&old.extrusions[5].forgeBody,
     "migrazione della cache conserva gli stadi precedenti e indipendenti");
 require(!old.extrusions[3].forgeBody&&!old.extrusions[4].forgeBody,"cache15 rigenera la funzione ripetuta e i derivati");
 DrawingEditorModel migrated;clientOk(prepareDrawingEditorModel(old,migrated));
 const auto restored=elementNamesOf(*old.extrusions[4].forgeBody);
 require(writeBodyBinary(*old.extrusions[4].forgeBody)==geometry&&restored->faces==names->faces&&restored->edges==names->edges&&restored->vertices==names->vertices,
     "migrazione ripristina gli stessi nomi sul B-rep identico");
 clientOk(encodeDocument(old,bytes));DocumentState current;clientOk(decodeDocument(bytes,current));
 for(const auto &feature:current.extrusions)require((feature.forgeBody&&feature.cachedGeometry)!=feature.deferredGeometry,"cache corrente conserva ogni stadio, residente o differito");
 require(current.extrusions[4].forgeBody&&current.extrusions[5].forgeBody,"cache corrente conserva i B-rep finali alla riapertura");
 DrawingEditorModel reopened;clientOk(prepareDrawingEditorModel(current,reopened));
 const auto persisted=elementNamesOf(*current.extrusions[4].forgeBody);
 require(persisted->faces==names->faces&&persisted->edges==names->edges&&persisted->vertices==names->vertices,"nomi persistiti identici dopo salvataggio e nuova lettura");
 source.version.checkinId=QUuid::createUuid();clientOk(encodeDocument(source,bytes));DocumentState archived;clientOk(decodeDocument(drawingLegacyPatternCache(source,bytes),archived));
 for(const auto &feature:archived.extrusions)require(feature.forgeBody&&feature.cachedGeometry,"check-in storico conserva la cache15 senza migrazione");
 std::cout<<"PASS pattern cache identity: selective migration, geometry/names invariant, current cache and archived snapshots\n";
}
void drawingPresentationIdentityReview(){
 using namespace ForgeCad;using namespace ForgeCad::Kernel;
 auto source=clientModel();
 SketchObject first;first.name="Schizzo nascosto";first.visible=false;
 SketchObject second;second.name="Schizzo visibile";
 source.sketches={first,second};normalizeModelHistory(source);
 const auto hash=[](const DocumentState &d){QByteArray bytes;clientOk(drawingModelDefinitionHash(d,bytes));return bytes;};
 const auto legacyHash=[](DocumentState d){d.version.checkinId=QUuid{};d.baseCheckinId=QUuid{};d.orientation={};d.lengthUnit=LengthUnit::Millimeter;
     QByteArray bytes;clientOk(encodeDocument(d,bytes,false));return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);};
 const auto stable=hash(source),legacy=legacyHash(source);
 auto partial=source;partial.extrusions[0].forgeBody.reset();
 require(hash(partial)==stable,"la disponibilita' della cache non cambia l'identita' della definizione");
 auto staged=source;ExtrusionObject next;next.feature=BodyFeature::Scale;next.featureId=81002;next.firstBody=0;next.scaleFactor=1.1;staged.extrusions.append(next);
 DrawingEditorModel stages;clientOk(prepareDrawingEditorModel(staged,stages));const auto complete=hash(staged);
 staged.extrusions.back().forgeBody.reset();
 require(hash(staged)==complete,"una cache parziale non arretra il tip usato nell'impronta geometrica");
 auto presentation=source;presentation.sketches[0].visible=true;presentation.sketches[1].visible=false;
 presentation.extrusions[0].visible=!presentation.extrusions[0].visible;
 presentation.modelBodies[0].visible=!presentation.modelBodies[0].visible;
 require(hash(presentation)==stable,"visibilita' di schizzi, feature e corpi non cambia l'identita' geometrica");
 bool matches=false;clientOk(drawingModelDefinitionMatches(presentation,stable,matches));require(matches,"piu' modifiche di presentazione conservano il modello");
 auto changed=source;changed.sketches[1].visible=false;
 clientOk(drawingModelDefinitionMatches(changed,legacy,matches));require(matches,"vecchia impronta verificata esattamente dopo il cambio di visibilita' di uno schizzo");
 changed=source;changed.extrusions[0].visible=!changed.extrusions[0].visible;
 clientOk(drawingModelDefinitionMatches(changed,legacy,matches));require(matches,"compatibilita' della vecchia visibilita' delle feature");
 changed=source;changed.modelBodies[0].visible=!changed.modelBodies[0].visible;
 clientOk(drawingModelDefinitionMatches(changed,legacy,matches));require(matches,"compatibilita' della vecchia visibilita' dei corpi");
 changed=source;changed.extrusions[0].primitive.size[0]+=2;
 clientOk(drawingModelDefinitionMatches(changed,stable,matches));require(!matches,"dimensioni reali cambiate invalidano l'impronta nuova");
 clientOk(drawingModelDefinitionMatches(changed,legacy,matches));require(!matches,"dimensioni reali cambiate invalidano anche l'impronta storica");
 changed=source;changed.calculationAccuracy=source.calculationAccuracy*.1;
 clientOk(drawingModelDefinitionMatches(changed,stable,matches));require(!matches,"la precisione resta parte della definizione");
 QTemporaryDir temporary;const auto sourcePath=temporary.filePath("visibilita.prt"),path=temporary.filePath("visibilita.drw");
 clientOk(saveDocumentFile(sourcePath,source));DrawingEditorModel model;clientOk(prepareDrawingEditorModel(source,model));
 DrawingFile file;file.modelPath="visibilita.prt";file.modelDefinitionHash=legacy;file.sheet.drawing.model=source.version;
 DrawingView view;view.kind=DrawingViewKind::ProjectedEdges;file.sheet.drawing.views={view};file.sheet.views={{view.id,"Vista",{100,100},{81001}}};
 std::vector<DrawingCurve> curves;clientOk(drawingViewCurves(model.snapshot,view,curves));
 const auto edge=std::find_if(curves.begin(),curves.end(),[](const auto &c){return std::abs(arcLength(*c.curve,c.range)-10)<1e-7;});require(edge!=curves.end(),"bordo per prova apertura dopo visibilita'");
 auto dimension=dimensionOfCurve(view,*edge,DrawingMeasure::EndpointDistance);file.sheet.drawing.dimensions={dimension};file.sheet.dimensions={{dimension.id,{100,140}}};
 clientOk(saveDrawingFile(path,file));source.sketches[1].visible=false;clientOk(saveDocumentFile(sourcePath,source));
 DrawingWindow reopened;clientOk(reopened.openPath(path));
 require(reopened.editor()->dimensionResult(dimension.id).status==DrawingDimensionStatus::Ready
     &&std::abs(reopened.editor()->dimensionResult(dimension.id).value-10)<1e-7,"apertura reale conserva la quota dopo il solo cambio di visibilita'");
 require(reopened.isModified()&&reopened.document().modelDefinitionHash==stable,"impronta storica migrata al controllo indipendente dalla presentazione");
 clientOk(reopened.savePath(path));
 std::cout<<"PASS drawing identity: visibility, exact legacy verification, geometry/precision rejection and native reopen with dimensions\n";
}
void multisheetPreparationReview(){
 using namespace ForgeCad;
 QTemporaryDir temporary;
 auto source=clientModel();DrawingEditorModel geometry;clientOk(prepareDrawingEditorModel(source,geometry));
 const auto path=temporary.filePath("preparation.prt");clientOk(saveDocumentFile(path,source));
 DrawingWindow window;clientOk(window.createFromModel(path));
 DrawingView view;view.kind=DrawingViewKind::ProjectedEdges;
 clientOk(window.editor()->insertView(view,{view.id,"Vista conservata",{100,110},{81001}}));
 clientOk(window.editor()->moveViewTitle(view.id,{120,135}));
 clientOk(window.duplicateSheet(0));clientOk(window.setActiveSheet(0));
 const auto encode=[](const DrawingFile &file){QByteArray bytes;clientOk(encodeDrawingFile(file,bytes));return bytes;};
 const auto before=encode(window.document());const auto active=window.activeSheet();
 const auto curve=window.editor()->curves(view.id).front().curve;
 const auto history=window.editor()->canUndo();
 struct Computations : QObject {
     int starts=0,cancelAt=0;
     bool eventFilter(QObject *,QEvent *event)override{
         if(event->type()==QEvent::ChildAdded){auto *child=static_cast<QChildEvent *>(event)->child();
             QObject::connect(child,&QObject::objectNameChanged,this,[this,child](const QString &name){
                 if(name!=QStringLiteral("drawingViewProgress"))return;
                 ++starts;
                 if(starts==cancelAt)QTimer::singleShot(0,child,[child]{QMetaObject::invokeMethod(child,"canceled",Qt::DirectConnection);});
             });
         }
         return false;
     }
 } computations;
 QApplication::instance()->installEventFilter(&computations);
 computations.cancelAt=2;
 const auto canceled=window.updateFromSource(path);
 require(!canceled.isEmpty()&&computations.starts==2&&encode(window.document())==before
         &&window.activeSheet()==active&&window.editor()->curves(view.id).front().curve==curve
         &&window.editor()->canUndo()==history,"annullamento sul secondo foglio conserva documento, cache attiva e storia");
 computations.starts=0;computations.cancelAt=0;
 clientOk(window.updateFromSource(path));
 require(computations.starts==2,"aggiornamento di due fogli avvia due calcoli, senza editor temporanei o ricalcolo attivo");
 require(encode(window.document())==before&&window.activeSheet()==active&&!window.editor()->canUndo(),
         "aggiornamento conserva presentazioni e foglio attivo e azzera la storia come prima");
 // La preparazione dati produce entrambe le viste senza widget; la fase5
 // ora conclude il foglio intero, con progressi aggregati monotoni.
 auto sheet=window.editor()->sheet();DrawingView extra=view;extra.id=QUuid::createUuid();
 sheet.drawing.views.push_back(extra);sheet.views.append({extra.id,"Seconda vista",{200,110},{81001}});
 int completed=0,previous=-1;computations.starts=0;
 const auto prepared=prepareDrawingSheet(sheet,geometry,[&](int phase){require(phase>=previous&&phase>=0&&phase<=5,"avanzamento del foglio monotono");previous=phase;if(phase==5)++completed;});
 require(completed==1&&previous==5&&prepared.curves.size()==2&&prepared.visibility.size()==2&&computations.starts==0,
         "preparazione dati del foglio senza widget e con un solo completamento");
 for(const auto &definition:sheet.drawing.views){const auto &curves=prepared.curves.at(definition.id);require(!curves.empty()&&prepared.visibility.at(definition.id),"risultato presente per entrambe le viste");
     for(const auto &curve:curves)require(curve.viewId==definition.id,"curve associate alla vista corretta");}
 std::cout<<"PASS multisheet preparation: two calculations instead of five, cancellation atomic, presentation/history preserved\n";
}
void multisheetTests(){
 using namespace ForgeCad;using namespace ForgeCad::Kernel;
 drawingPatternCacheIdentityReview();
 drawingPresentationIdentityReview();
 const auto encoded=[](const DrawingFile &file){QByteArray bytes;clientOk(encodeDrawingFile(file,bytes));return bytes;};
 QTemporaryDir temporary;const auto sourcePath=temporary.filePath("multiparte.prt"),path=temporary.filePath("multifoglio.drw");
 DocumentState source=clientModel();DrawingEditorModel geometry;clientOk(prepareDrawingEditorModel(source,geometry));clientOk(saveDocumentFile(sourcePath,source));clientOk(checkoutWorkspaceDocument(sourcePath,source,"qa"));RevisionRecord modelA;clientOk(checkinWorkspaceDocument(sourcePath,source,"M-A","",modelA));const auto originalModel=clientRead(sourcePath);
 DrawingWindow window;clientOk(window.createFromModel(sourcePath));window.resize(1280,850);window.show();QApplication::processEvents();
 auto block=window.editor()->sheet().titleBlock;clientOk(window.editor()->setPageSettings("Generale",{420,297},block));
 DrawingView view;view.kind=DrawingViewKind::ProjectedEdges;view.scale=3;clientOk(window.editor()->insertView(view,{view.id,"Vista principale",{100,140},{81001}}));DrawingDimension dimension;const DrawingCurve *edge=nullptr;
 for(const auto &curve:window.editor()->curves(view.id))if(std::abs(arcLength(*curve.curve,curve.range)-10)<1e-7){dimension=dimensionOfCurve(view,curve,DrawingMeasure::EndpointDistance);edge=&curve;break;}
 require(edge,"bordo per prova multifoglio");const auto startRef=drawingAttachment(view,*edge,geometry.snapshot,DrawingPointRole::Start),endRef=drawingAttachment(view,*edge,geometry.snapshot,DrawingPointRole::End);clientOk(window.editor()->addDimension(dimension,{100,180}));
 DrawingAnnotation datum;datum.text.clear();datum.viewId=view.id;datum.position={40,90};datum.reference=startRef;datum.technical=DrawingTechnicalAnnotation{};datum.technical->label="A";clientOk(window.editor()->addAnnotation(datum));DrawingAnnotation frame=datum;frame.id=QUuid::createUuid();frame.position={170,120};frame.technical->kind=DrawingTechnicalKind::FeatureControl;frame.technical->label.clear();frame.technical->characteristic=DrawingGeometricCharacteristic::Perpendicularity;frame.technical->tolerance=.05;frame.technical->datums={datum.id};clientOk(window.editor()->addAnnotation(frame));
 DrawingAnnotation texture=datum;texture.id=QUuid::createUuid();texture.position={170,85};texture.technical=DrawingTechnicalAnnotation{};texture.technical->kind=DrawingTechnicalKind::SurfaceTexture;texture.technical->surfaceTexture=DrawingSurfaceTexture{DrawingRoughnessParameter::Rz,.8,DrawingMaterialRemoval::Required,QStringLiteral("Rettifica")};clientOk(window.editor()->addAnnotation(texture));
 DrawingAxis axis;axis.viewId=view.id;axis.references={startRef,endRef};clientOk(window.editor()->addAxis(axis));
 auto numberPresentation=window.editor()->sheet().dimensions[0].presentation;numberPresentation.numberingExcluded=true;numberPresentation.prefix="(";numberPresentation.suffix=")";clientOk(window.editor()->updateDimension(dimension,numberPresentation));
 clientOk(window.editor()->setDimensionNumbering({true,7,6,3,true}));
 clientOk(window.savePath(path));require(!window.isModified()&&QJsonDocument::fromJson(clientRead(path)).object()["schema"].toInt()==1,"salvataggio mono preserva contenitore1");
 DrawingFile textureReopened;clientOk(loadDrawingFile(path,textureReopened));const auto &storedTexture=textureReopened.sheet.annotations[2];require(storedTexture.id==texture.id&&storedTexture.technical->surfaceTexture->parameter==DrawingRoughnessParameter::Rz&&storedTexture.technical->surfaceTexture->value==.8&&storedTexture.technical->surfaceTexture->removal==DrawingMaterialRemoval::Required&&storedTexture.technical->surfaceTexture->process=="Rettifica","file .drw conserva rugosità strutturata e identità");
 auto relation=window.editor()->sheet();DrawingView child;DrawingViewLayout childLayout{child.id,"Derivata",{220,140},{81001}};childLayout.relation.kind=DrawingDerivedKind::Orthographic;childLayout.relation.parentId=view.id;relation.drawing.views.push_back(child);relation.views.append(childLayout);clientOk(synchronizeDrawingViews(relation));DrawingSheet relationCopy;clientOk(cloneDrawingSheet(relation,relationCopy));require(relationCopy.views[1].relation.parentId==relationCopy.drawing.views[0].id&&relationCopy.views[1].relation.parentId!=view.id&&relationCopy.axes[0].id!=axis.id&&relationCopy.axes[0].viewId==relationCopy.drawing.views[0].id,"copia rimappa madre, derivata e asse");
 auto persistent=window.editor()->sheet();freezeDrawingNumbering(persistent);persistent.dimensionNumbering.firstDimension=dimension.id;const auto deletedId=QUuid::createUuid();persistent.dimensionNumbering.assignments.insert(deletedId,8);persistent.dimensionNumbering.nextNumber=9;DrawingSheet persistentCopy;clientOk(cloneDrawingSheet(persistent,persistentCopy));require(persistentCopy.dimensionNumbering.assignments.size()==2&&!persistentCopy.dimensionNumbering.assignments.contains(dimension.id)&&!persistentCopy.dimensionNumbering.assignments.contains(deletedId)&&persistentCopy.dimensionNumbering.assignments.value(persistentCopy.dimensions[0].dimensionId)==7&&persistentCopy.dimensionNumbering.firstDimension==persistentCopy.dimensions[0].dimensionId,"clone rimappa quote e riserve persistenti mantenendo numeri");
 auto literal=window.editor()->sheet();literal.title=view.id.toString(QUuid::WithoutBraces);DrawingSheet literalCopy;clientOk(cloneDrawingSheet(literal,literalCopy));require(literalCopy.title==literal.title,"copia non sostituisce UUID scritti nei testi liberi");
 const auto first=drawingSheetId(window.document(),0);const auto saved=encoded(window.document());
 clientOk(window.duplicateSheet(0));require(window.sheetCount()==2&&window.activeSheet()==1&&window.isModified(),"duplica seleziona nuovo foglio");const auto copyId=drawingSheetId(window.document(),1);const auto copy=window.editor()->sheet();const auto copyView=copy.drawing.views[0].id,copyDimension=copy.drawing.dimensions[0].id;
 require(copyView!=view.id&&copyDimension!=dimension.id&&copy.annotations[0].id!=datum.id&&copy.annotations[1].technical->datums[0]==copy.annotations[0].id,"duplicazione rinnova UUID e collegamenti ai datum");require(copy.axes[0].id!=axis.id&&window.editor()->axisResult(copy.axes[0].id).status==DrawingDimensionStatus::Ready,"asse della copia pronto e indipendente");require(copy.drawing.dimensions[0].viewId==copyView&&window.editor()->annotationResult(copy.annotations[1].id).status==DrawingDimensionStatus::Ready,"riferimenti della copia risolti localmente");require(std::abs(window.editor()->dimensionResult(copyDimension).value-10)<1e-7,"quota esatta della copia");
 require(copy.annotations[2].id!=texture.id&&copy.annotations[2].viewId==copyView&&copy.annotations[2].technical->surfaceTexture->value==.8&&window.editor()->annotationResult(copy.annotations[2].id).status==DrawingDimensionStatus::Ready,"duplicazione rimappa aggancio e UUID della rugosità preservando micrometri");
 clientOk(window.editor()->undo());require(window.sheetCount()==1&&!window.isModified()&&encoded(window.document())==saved,"Undo duplicazione ritorna al file salvato");clientOk(window.editor()->redo());require(drawingSheetId(window.document(),1)==copyId,"Redo conserva identita' duplicata");
 clientOk(window.editor()->removeAnnotation(copy.annotations[0].id));require(window.editor()->annotationResult(copy.annotations[1].id).status==DrawingDimensionStatus::Missing,"datum rimosso rende orfana solo la copia");clientOk(window.setActiveSheet(0));require(window.editor()->annotationResult(frame.id).status==DrawingDimensionStatus::Ready,"foglio originale isolato");clientOk(window.editor()->undo());require(window.activeSheet()==1&&window.editor()->annotationResult(copy.annotations[1].id).status==DrawingDimensionStatus::Ready,"Undo globale torna al foglio modificato");
 clientOk(window.addSheet("Dettagli",{210,297}));require(window.sheetCount()==3&&window.editor()->sheet().drawing.views.empty()&&window.editor()->sheet().size==QSizeF(210,297),"nuovo foglio vuoto A4 verticale");const auto third=drawingSheetId(window.document(),2);require(window.editor()->pageContext().sheetNumber==3&&window.editor()->pageContext().sheetCount==3,"cartiglio 3 di 3");
 auto *tabs=window.findChild<QTabBar *>("drawingSheetTabs");require(tabs&&tabs->count()==3&&tabs->isMovable(),"schede inferiori modificabili");tabs->setCurrentIndex(0);require(window.activeSheet()==0,"selezione da scheda Qt");tabs->moveTab(0,2);require(drawingSheetId(window.document(),window.activeSheet())==first&&drawingSheetId(window.document(),2)==first,"riordino Qt mantiene il foglio attivo");clientOk(window.editor()->undo());require(drawingSheetId(window.document(),0)==first,"Undo ordine");clientOk(window.editor()->redo());clientOk(window.moveSheet(2,0));
 const auto beforeNavigation=encoded(window.document());clientOk(window.setActiveSheet(2));clientOk(window.setActiveSheet(0));require(encoded(window.document())==beforeNavigation,"navigazione non cambia documento");
 clientOk(window.renameSheet(1,"Sezioni"));require(window.document().otherSheets[0].title=="Sezioni"&&window.editor()->sheet().title=="Generale","rinomina foglio inattivo");const auto beforeInvalid=encoded(window.document());require(!window.addSheet("",{210,297}).isEmpty()&&!window.renameSheet(1,"").isEmpty()&&!window.moveSheet(-1,1).isEmpty()&&encoded(window.document())==beforeInvalid,"operazioni invalide atomiche");
 clientOk(window.savePath(path));require(!window.isModified(),"file multifoglio salvato");DrawingFile reopened;clientOk(loadDrawingFile(path,reopened));require(drawingSheetCount(reopened)==3&&reopened.sheetIds==window.document().sheetIds&&QJsonDocument::fromJson(clientRead(path)).object()["schema"].toInt()==2,"schema2 e UUID persistenti");
 clientOk(window.renameSheet(1,"Sezioni modificate"));clientOk(window.editor()->undo());require(!window.isModified(),"Undo dopo Salva ritorna pulito anche con percorsi relativi");clientOk(window.editor()->redo());require(window.isModified(),"Redo dopo Salva");clientOk(window.editor()->undo());
 require(reopened.sheet.dimensionNumbering.enabled&&reopened.otherSheets[0].dimensionNumbering.excludeParenthesized&&reopened.otherSheets[0].dimensions[0].presentation.numberingExcluded&&reopened.otherSheets[0].dimensionNumbering.firstNumber==7&&!reopened.otherSheets[1].dimensionNumbering.enabled,"salvataggio e riapertura preservano numerazione solo sui fogli quotati e duplicati");
 const auto reject=[&](QJsonObject json){auto target=reopened;const auto before=encoded(target);require(!decodeDrawingFile(QJsonDocument(json).toJson(),target).isEmpty()&&encoded(target)==before,"codec multifoglio rifiuta atomicamente dati malformati");};
 const auto object=QJsonDocument::fromJson(encoded(reopened)).object();auto bad=object;bad["schema"]=1;reject(bad);bad=object;bad["schema"]=2.5;reject(bad);bad=object;bad["sheets"]=QJsonArray{};reject(bad);bad=object;auto entries=bad["sheets"].toArray();auto item=entries[1].toObject();item["id"]=entries[0].toObject()["id"];entries[1]=item;bad["sheets"]=entries;reject(bad);bad=object;entries=bad["sheets"].toArray();item=entries[1].toObject();item["future"]=true;entries[1]=item;bad["sheets"]=entries;reject(bad);
 auto invalidFile=reopened;invalidFile.otherSheets[0].drawing.model.documentId=QUuid::createUuid();QByteArray intact="intatto";require(!encodeDrawingFile(invalidFile,intact).isEmpty()&&intact=="intatto","modelli discordanti rifiutati");invalidFile=reopened;invalidFile.otherSheets[0].drawing.views[0].id=view.id;invalidFile.otherSheets[0].views[0].viewId=view.id;require(!encodeDrawingFile(invalidFile,intact).isEmpty(),"collisioni UUID tra fogli rifiutate");
 DrawingFile limit=reopened;limit.otherSheets.clear();limit.sheetIds={first};for(int i=1;i<64;++i){DrawingSheet empty;empty.drawing.version=limit.sheet.drawing.version;empty.drawing.model=limit.sheet.drawing.model;limit.otherSheets.append(empty);limit.sheetIds.append(QUuid::createUuid());}clientOk(encodeDrawingFile(limit,intact));limit.otherSheets.append(limit.otherSheets.back());limit.sheetIds.append(QUuid::createUuid());require(!encodeDrawingFile(limit,intact).isEmpty(),"limite64fogli verificato");
 const auto qa=QStringLiteral("/tmp/forgecad-multisheet-native-qa");QDir().mkpath(qa);DrawingPdfReport report;
 struct PdfEditors : QObject {
     static int count() {
         int editors = 0;
         for (auto *widget : QApplication::topLevelWidgets())
             if (dynamic_cast<DrawingSheetEditor *>(widget)) ++editors;
         return editors;
     }
     int peak = count();
     bool eventFilter(QObject *watched, QEvent *event) override {
         if (event->type() == QEvent::ChildAdded && dynamic_cast<DrawingSheetEditor *>(watched))
             peak = std::max(peak, count());
         return false;
     }
 } pdfEditors;
 const int existing = pdfEditors.peak;
 qApp->installEventFilter(&pdfEditors);
 clientOk(window.exportPdfPath(qa+"/tutti.pdf",report));
 qApp->removeEventFilter(&pdfEditors);
 require(pdfEditors.peak == existing + 1 && PdfEditors::count() == existing,
         "il PDF multipagina crea un solo editor temporaneo alla volta e lo rilascia");
 clientOk(window.setActiveSheet(2));clientOk(window.exportPdfPath(qa+"/attivo.pdf",report,false));require(clientRead(sourcePath)==originalModel,"esportazione non riscrive modello");
 const auto pageCount=[](const QByteArray &pdf){auto matches=QRegularExpression(QStringLiteral("/Type\\s*/Page\\b")).globalMatch(QString::fromLatin1(pdf));int count=0;while(matches.hasNext()){matches.next();++count;}return count;};require(pageCount(clientRead(qa+"/tutti.pdf"))==3&&pageCount(clientRead(qa+"/attivo.pdf"))==1,"PDF tutte/attiva hanno3/1pagine");require(!clientRead(qa+"/tutti.pdf").contains("/Subtype /Image"),"PDF multifoglio vettoriale");
 clientOk(window.setActiveSheet(0));QApplication::processEvents();window.editor()->fitSheet();window.grab().save(qa+"/editor.png");
 const auto beforeManager=encoded(window.document());
 QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog *>("drawingManageSheetsDialog");require(dialog,"gestore Qt aperto");auto *table=dialog->findChild<QTableWidget *>("drawingSheetsTable");require(table&&table->rowCount()==3,"gestore mostra tutti i fogli");table->item(1,1)->setText("Sezioni GUI");auto *tools=table->cellWidget(1,3);require(tools,"operazioni del foglio");tools->findChildren<QPushButton *>().front()->click();require(window.document().sheet.title=="Sezioni GUI","gestore applica rinomina e ordine");dialog->grab().save(qa+"/gestore.png");dialog->reject();});window.findChild<QAction *>("drawingManageSheetsAction")->trigger();
 clientOk(window.editor()->undo());clientOk(window.editor()->undo());require(encoded(window.document())==beforeManager,"Undo ripristina operazioni del gestore");
 QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog *>("drawingNewSheetDialog");require(dialog,"nuovo foglio Qt");dialog->findChild<QLineEdit *>("drawingNewSheetName")->setText("Nuovo da UI");dialog->grab().save(qa+"/nuovo.png");dialog->findChild<QDialogButtonBox *>()->accepted();});window.findChild<QAction *>("drawingNewSheetAction")->trigger();require(window.sheetCount()==4,"nuovo foglio dalla UI");clientOk(window.editor()->undo());require(window.sheetCount()==3,"Undo inserimento da UI");
 const auto beforeCancel=encoded(window.document());QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog *>("drawingNewSheetDialog");require(dialog,"dialogo nuovo cancellabile");dialog->reject();});window.findChild<QAction *>("drawingNewSheetAction")->trigger();require(encoded(window.document())==beforeCancel,"annulla nuovo foglio non modifica tavola");
 QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog *>("drawingPdfSheetsDialog");require(dialog&&dialog->findChild<QRadioButton *>("drawingPdfAllSheets")&&dialog->findChild<QRadioButton *>("drawingPdfCurrentSheet"),"scelta PDF tutti/attivo");dialog->grab().save(qa+"/pdf-dialog.png");dialog->reject();});window.findChild<QAction *>("drawingExportPdfAction")->trigger();
 clientOk(window.setActiveSheet(1));double low=1e300,high=-1e300;for(const auto &c:window.editor()->curves(copyView))for(double t:{c.range.lo,c.range.hi}){const auto p=view.plane.toLocal(c.curve->point(t));low=std::min(low,p.x());high=std::max(high,p.x());}clientOk(window.editor()->setViewBreak(copyView,DrawingViewBreak{false,low+.7*(high-low),low+.9*(high-low),1}));clientOk(window.setActiveSheet(0));
 auto badSource=source;badSource.extrusions[0].primitive.size[0]=1;badSource.extrusions[0].cachedGeometry=false;{CadViewport viewport;viewport.loadDocument(badSource);badSource=viewport.currentDocument();}const auto badPath=temporary.filePath("ridotto.prt");clientOk(saveDocumentFile(badPath,badSource));const auto beforeUpdate=encoded(window.document());require(!window.updateFromSource(badPath).isEmpty()&&encoded(window.document())==beforeUpdate&&std::abs(window.editor()->dimensionResult(dimension.id).value-10)<1e-7,"aggiornamento invalido su foglio inattivo lascia intera tavola immutata");clientOk(window.setActiveSheet(1));clientOk(window.editor()->setViewBreak(copyView,{}));clientOk(window.setActiveSheet(0));
 clientOk(window.pinModelRevision(modelA.version));clientOk(window.savePath(path));clientOk(window.runRevisionAction(DrawingWindow::RevisionAction::Checkout,"qa"));clientOk(window.runRevisionAction(DrawingWindow::RevisionAction::Checkin,"T-A","Tre fogli"));const DocumentVersion archivedA{window.document().sheet.drawing.version.documentId,window.document().baseCheckinId};
 clientOk(window.runRevisionAction(DrawingWindow::RevisionAction::Checkout,"qa"));clientOk(checkoutWorkspaceDocument(sourcePath,source,"qa"));source.extrusions[0].primitive.size[0]=16;source.extrusions[0].cachedGeometry=false;{CadViewport viewport;viewport.loadDocument(source);source=viewport.currentDocument();}RevisionRecord modelB;clientOk(checkinWorkspaceDocument(sourcePath,source,"M-B","",modelB));clientOk(window.pinModelRevision(modelB.version));
 for(int i=0;i<2;++i){clientOk(window.setActiveSheet(i));const auto &s=window.editor()->sheet();require(s.drawing.model.checkinId==modelB.version.checkinId&&std::abs(window.editor()->dimensionResult(s.drawing.dimensions[0].id).value-16)<1e-7,"aggiornamento modello applicato a tutti i fogli quotati");}
 clientOk(window.removeSheet(2));clientOk(window.savePath(path));clientOk(window.runRevisionAction(DrawingWindow::RevisionAction::Checkin,"T-B","Due fogli"));
 DrawingWindow historical;clientOk(historical.openRevision(path,archivedA));require(historical.sheetCount()==3&&historical.editor()->isReadOnly(),"storico A conserva tre fogli");clientOk(historical.setActiveSheet(1));require(std::abs(historical.editor()->dimensionResult(copyDimension).value-10)<1e-7&&historical.editor()->pageContext().sheetNumber==2,"storico conserva modello A e cartiglio2/3");require(!historical.addSheet("Vietato",{210,297}).isEmpty()&&!historical.renameSheet(0,"Vietato").isEmpty()&&!historical.duplicateSheet(0).isEmpty()&&!historical.moveSheet(0,1).isEmpty()&&!historical.removeSheet(0).isEmpty()&&!historical.editor()->undo().isEmpty(),"storico protegge tutte le mutazioni");require(!historical.findChild<QAction *>("drawingNewSheetAction")->isEnabled()&&!historical.findChild<QTabBar *>("drawingSheetTabs")->isMovable(),"azioni protette e navigazione disponibile");
 const auto currentModel=clientRead(sourcePath);clientOk(historical.exportPdfPath(qa+"/storico-a.pdf",report));require(pageCount(clientRead(qa+"/storico-a.pdf"))==3&&clientRead(sourcePath)==currentModel,"PDF storico A multipagina senza modifica modello B");
 require(historical.editor()->sheet().dimensionNumbering.enabled&&historical.editor()->sheet().dimensionNumbering.excludeParenthesized&&historical.editor()->sheet().dimensions[0].presentation.numberingExcluded&&historical.editor()->sheet().dimensionNumbering.firstNumber==7,"storico e clone conservano numerazione per foglio");
 const auto copyPath=temporary.filePath("copia-indipendente.drw");const auto oldDocumentId=historical.document().sheet.drawing.version.documentId;clientOk(historical.savePath(copyPath));require(!historical.editor()->isReadOnly()&&historical.sheetCount()==3&&historical.document().sheet.drawing.version.documentId!=oldDocumentId,"Salva con nome crea intera tavola indipendente");for(int i=0;i<3;++i)require(drawingSheetAt(historical.document(),i).drawing.version.documentId==historical.document().sheet.drawing.version.documentId,"identita' comune rinnovata su ogni foglio");
 clientOk(historical.removeSheet(2));clientOk(historical.removeSheet(1));require(!historical.removeSheet(0).isEmpty(),"ultimo foglio protetto");clientOk(historical.editor()->undo());clientOk(historical.editor()->undo());require(historical.sheetCount()==3&&drawingSheetId(historical.document(),2)==third,"Undo ripristina i fogli rimossi con identita' originale");
 multisheetPreparationReview();
 std::cout<<"PASS multifoglio: codec1/2, UUID, isolamento datum/quote, schede/riordino, Undo globale, PDF3/1, modello10->16, revisioni A/B e Salva con nome\n";
}
}
