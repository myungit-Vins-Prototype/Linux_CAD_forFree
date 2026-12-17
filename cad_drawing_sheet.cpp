#include "cad_drawing_sheet.h"
#include "cad_drawing_center_selection.h"
#include "cad_drawing_break.h"
#include "cad_drawing_annotations.h"
#include "cad_drawing_derived.h"
#include "cad_drawing_dimension.h"
#include "cad_drawing_numbering.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QHash>
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace ForgeCad {
namespace {
void require(bool condition,const char *message){if(!condition)throw std::invalid_argument(message);}
void ok(const QString &error){if(!error.isEmpty())throw std::runtime_error(error.toStdString());}
bool finite(const QPointF &point){return std::isfinite(point.x())&&std::isfinite(point.y())&&std::abs(point.x())<=1e7&&std::abs(point.y())<=1e7;}
QJsonArray pointJson(const QPointF &point){return {point.x(),point.y()};}
QPointF readPoint(const QJsonValue &value){
    require(value.isArray(),"Posizione del foglio assente.");const auto array=value.toArray();
    require(array.size()==2&&array[0].isDouble()&&array[1].isDouble(),"Posizione del foglio non valida.");
    const QPointF point(array[0].toDouble(),array[1].toDouble());require(finite(point),"Posizione del foglio non finita.");return point;
}
QUuid readId(const QJsonValue &value){require(value.isString(),"Identita' del foglio assente.");const QUuid id(value.toString());require(!id.isNull(),"Identita' del foglio non valida.");return id;}
DrawingDocument axisSupportDocument(const DrawingSheet &sheet){
    auto document=sheet.drawing;document.dimensions.clear();
    for(const auto &axis:sheet.axes)document.dimensions.push_back(drawingAxisSupport(axis));
    return document;
}
DrawingDocument annotationSupportDocument(const DrawingSheet &sheet){
    auto document=sheet.drawing;document.dimensions.clear();
    for(const auto &note:sheet.annotations)if(note.reference)document.dimensions.push_back(drawingAnnotationSupport(note));
    return document;
}
DrawingDocument centerSupportDocument(const DrawingSheet &sheet){
    auto document=sheet.drawing;document.dimensions.clear();
    for(const auto &mark:sheet.centerMarks)document.dimensions.push_back(drawingCenterSupport(mark));
    return document;
}
void validate(const DrawingSheet &sheet){
    require(std::isfinite(sheet.scale)&&sheet.scale>=1e-6&&sheet.scale<=1e6,"Scala del foglio non valida.");
    require(!sheet.title.trimmed().isEmpty()&&sheet.title.size()<=256,"Titolo della tavola non valido.");
    require(std::isfinite(sheet.size.width())&&std::isfinite(sheet.size.height())&&sheet.size.width()>=50&&sheet.size.height()>=50
            &&sheet.size.width()<=2000&&sheet.size.height()<=2000,"Dimensioni del foglio non valide.");
    require(sheet.views.size()==qsizetype(sheet.drawing.views.size())&&sheet.dimensions.size()==qsizetype(sheet.drawing.dimensions.size()),"Presentazione del foglio incompleta.");
    ok(validateDrawingStyle(sheet.style));
    ok(validateDrawingDimensionNumbering(sheet.dimensionNumbering,sheet.dimensions.size()));
    ok(validateDrawingFrame(sheet));
    const auto &block=sheet.titleBlock;
    require(block.code.size()<=128&&block.organization.size()<=128&&block.author.size()<=128&&block.date.size()<=32,"Campi del cartiglio troppo lunghi.");
    for(const auto &field:{block.code,block.organization,block.author,block.date})for(const QChar c:field)require(c.isPrint(),"Il cartiglio contiene caratteri non stampabili.");
    require(!block.visible||block.customLayout||(sheet.size.width()>=195&&sheet.size.height()>=80),"Foglio troppo piccolo per il cartiglio: minimo 195 x 80 mm.");
    require(sheet.revisionTable.notes.size()<=1000,"Troppe annotazioni nella tabella revisioni.");QSet<QUuid> revisions;
    for(const auto &row:sheet.revisionTable.notes){
        require(!row.checkinId.isNull()&&!revisions.contains(row.checkinId)&&row.description.size()<=8192&&row.verifiedBy.size()<=256,"Riga della tabella revisioni non valida.");revisions.insert(row.checkinId);
        for(const auto &field:{row.description,row.verifiedBy})for(const auto c:field)require(c.isPrint()||c=='\n'||c=='\t',"Caratteri non stampabili nella tabella revisioni.");
    }
    require(!sheet.revisionTable.visible||sheet.size.width()>=195,"Foglio troppo stretto per la tabella revisioni: minimo 195 mm.");
    ok(validateDrawingRelations(sheet));
    for(const auto &v:sheet.drawing.views)if(v.step||v.bend){
        const auto l=std::find_if(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &p){return p.viewId==v.id;});
        require(l!=sheet.views.cend()&&(l->relation.step||l->relation.bend)&&l->relation.kind==DrawingDerivedKind::Section&&!l->showMesh,"La sezione composta non supporta facce ombreggiate.");
        require(std::none_of(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &p){return p.relation.parentId==v.id;}),"La sezione composta non supporta viste dipendenti.");
    }
    for(const auto &layout:sheet.views)if(layout.interruption){
        const auto view=std::find_if(sheet.drawing.views.cbegin(),sheet.drawing.views.cend(),[&](const auto &v){return v.id==layout.viewId;});
        require(view!=sheet.drawing.views.cend(),"Vista interrotta assente.");ok(validateDrawingBreak(*view,layout));
        require(std::none_of(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &v){return v.relation.parentId==layout.viewId;}),"La vista interrotta non puo' avere viste dipendenti: rimuovere prima l'interruzione.");
    }
    require(sheet.axes.size()<=10000,"Troppi assi nella tavola.");QSet<QUuid> axisIds;
    for(const auto &v:sheet.drawing.views)axisIds.insert(v.id);
    for(const auto &d:sheet.drawing.dimensions)axisIds.insert(d.id);
    require(sheet.annotations.size()<=10000,"Troppe annotazioni nella tavola.");
    for(const auto &note:sheet.annotations){
        require(!note.id.isNull()&&!axisIds.contains(note.id),"Identita' della nota nulla o duplicata.");axisIds.insert(note.id);
    }
    require(sheet.centerMarks.size()<=10000,"Troppi centri nella tavola.");
    for(const auto &mark:sheet.centerMarks){
        require(!mark.id.isNull()&&!axisIds.contains(mark.id),"Identita' del centro nulla o duplicata.");axisIds.insert(mark.id);
        const auto layout=std::find_if(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &v){return v.viewId==mark.viewId;});
        require(layout!=sheet.views.cend()&&mark.reference.axisId.isNull()&&mark.reference.role==DrawingPointRole::Curve
                &&layout->features.contains(mark.reference.curve.featureId),"Il centro deve riferire una curva della propria vista.");
    }
    if(!sheet.centerMarks.isEmpty()){QByteArray checked;ok(encodeDrawingDocument(centerSupportDocument(sheet),checked));}
    const auto documentIds=axisIds;QHash<QUuid,QUuid> axisViews;
    for(const auto &axis:sheet.axes){
        require(!axis.id.isNull()&&!axisIds.contains(axis.id)&&!axis.name.trimmed().isEmpty()&&axis.name.size()<=128,"Identita' o nome dell'asse non validi.");axisIds.insert(axis.id);axisViews.insert(axis.id,axis.viewId);
        for(const auto c:axis.name)require(c.isPrint(),"Nome dell'asse non stampabile.");
        require(std::isfinite(axis.extension)&&axis.extension>=0&&axis.extension<=1000&&(!axis.endExtension||(std::isfinite(*axis.endExtension)&&*axis.endExtension>=0&&*axis.endExtension<=1000))&&(axis.kind==DrawingAxisKind::ThroughPoints||axis.kind==DrawingAxisKind::BetweenLines)&&axis.references.size()==2,"Definizione dell'asse non valida.");
        const auto layout=std::find_if(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &l){return l.viewId==axis.viewId;});require(layout!=sheet.views.cend(),"Vista dell'asse assente.");
        for(const auto &ref:axis.references){
            require(ref.axisId.isNull(),"Dipendenza ricorsiva fra assi non supportata.");
            if(!drawingDatum(ref.role))require(layout->features.contains(ref.curve.featureId),"Asse collegato a un corpo estraneo alla vista.");
            require(axis.kind==DrawingAxisKind::BetweenLines?ref.role==DrawingPointRole::Curve:(ref.role!=DrawingPointRole::Curve&&ref.role!=DrawingPointRole::AxisX&&ref.role!=DrawingPointRole::AxisY),"Tipo di aggancio incompatibile con l'asse.");
        }
    }
    if(!sheet.axes.isEmpty()){QByteArray checked;ok(encodeDrawingDocument(axisSupportDocument(sheet),checked));}
    for(const auto &note:sheet.annotations){
        ok(validateDrawingTechnicalAnnotation(note,&sheet));
        require(note.technical.has_value()||(!note.text.trimmed().isEmpty()&&note.text.size()<=8192),"Testo della nota vuoto o troppo lungo.");
        for(const auto c:note.text)require(c.isPrint()||c=='\n'||c=='\t',"Caratteri non stampabili nella nota.");
        require(finite(note.position)&&std::isfinite(note.width)&&note.width>=5&&note.width<=1000&&std::isfinite(note.height)&&note.height>=1&&note.height<=20,"Impaginazione della nota non valida.");
        require(note.reference.has_value()!=note.viewId.isNull(),"Vista e aggancio del richiamo incoerenti.");
        if(!note.reference)continue;
        const auto &ref=*note.reference;require(!drawingDatum(ref.role)&&ref.role!=DrawingPointRole::Curve,"Il richiamo richiede un punto geometrico.");
        const auto layout=std::find_if(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &l){return l.viewId==note.viewId;});require(layout!=sheet.views.cend(),"Vista del richiamo assente.");
        if(ref.axisId.isNull())require(layout->features.contains(ref.curve.featureId),"Richiamo collegato a un corpo estraneo alla vista.");
        else {require(!documentIds.contains(ref.axisId),"Identita' asse del richiamo confusa con altri elementi.");if(axisViews.contains(ref.axisId))require(axisViews.value(ref.axisId)==note.viewId,"Asse del richiamo appartenente a un'altra vista.");}
    }
    if(!sheet.annotations.isEmpty()){QByteArray checked;ok(encodeDrawingDocument(annotationSupportDocument(sheet),checked));}
    QSet<QUuid> viewIds,dimensionIds;
    for(const auto &view:sheet.drawing.views)viewIds.insert(view.id);
    for(const auto &dimension:sheet.drawing.dimensions)dimensionIds.insert(dimension.id);
    for(const auto &layout:sheet.views){
        require(viewIds.remove(layout.viewId)&&finite(layout.position)&&!layout.title.trimmed().isEmpty()&&layout.title.size()<=256
                &&!layout.features.isEmpty()&&layout.features.size()<=10000,"Presentazione della vista non valida.");
        require(!layout.titleOffset||finite(*layout.titleOffset),"Posizione del titolo non valida.");
        QSet<quint64> features;for(auto id:layout.features){require(id&&!features.contains(id),"Sorgente della vista nulla o duplicata.");features.insert(id);}
    }
    for(const auto &layout:sheet.dimensions){require(dimensionIds.remove(layout.dimensionId)&&finite(layout.position),"Presentazione della quota non valida.");ok(validateDrawingDimensionPresentation(layout.presentation));}
    for(const auto &dimension:sheet.drawing.dimensions){
        const auto layout=std::find_if(sheet.views.cbegin(),sheet.views.cend(),[&](const auto &view){return view.viewId==dimension.viewId;});
        require(layout!=sheet.views.cend()&&(!dimension.section.featureId||layout->features.contains(dimension.section.featureId)),"La quota riferisce un corpo estraneo alla vista.");
        for(const auto &ref:dimension.references)if(ref.axisId.isNull()){if(!drawingDatum(ref.role))require(layout->features.contains(ref.curve.featureId),"Un aggancio della quota riferisce un corpo estraneo alla vista.");}
            else {if(axisViews.contains(ref.axisId))require(axisViews.value(ref.axisId)==dimension.viewId,"Asse della quota appartenente a un’altra vista.");require(!documentIds.contains(ref.axisId),"Identita’ dell’asse confusa con vista o quota.");}
    }
}
}
DrawingAttachmentResolver drawingSheetAttachmentResolver(const DrawingSheet &sheet,const DrawingView &view,
    const DrawingModelSnapshot &model,const std::vector<DrawingCurve> &curves){
    return [&sheet,&view,&model,&curves](const DrawingAttachment &ref){
        DrawingResolvedAttachment out;out.status=DrawingDimensionStatus::Missing;out.message=QStringLiteral("Asse associato non trovato.");
        const DrawingAxis *axis=nullptr;for(const auto &candidate:sheet.axes)if(candidate.id==ref.axisId){axis=&candidate;break;}
        if(!axis||axis->viewId!=view.id)return out;
        const auto result=evaluateDrawingAxis(*axis,view,model,curves);out.status=result.status;out.message=result.message;
        if(out.status!=DrawingDimensionStatus::Ready)return out;
        out.first=result.first;out.second=result.second;out.isLine=ref.role==DrawingPointRole::Curve;out.isPoint=!out.isLine;
        const double fraction=ref.role==DrawingPointRole::End?1:ref.role==DrawingPointRole::Midpoint?.5:ref.role==DrawingPointRole::Nearest?ref.fraction:0;
        out.point=out.first+fraction*(out.second-out.first);return out;
    };
}
bool drawingUsesSheetScale(const DrawingSheet &sheet){
    return sheet.scale!=1.0 || std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.scaleSource.has_value();});
}
double drawingSheetScale(const DrawingSheet &sheet){
    if(!drawingUsesSheetScale(sheet))for(const auto &layout:sheet.views)if(layout.relation.parentId.isNull())
        for(const auto &view:sheet.drawing.views)if(view.id==layout.viewId)return view.scale;
    return sheet.scale;
}
QString drawingScaleText(double scale){
    return scale<1.0?QStringLiteral("1:%1").arg(1.0/scale,0,'g',8):QStringLiteral("%1:1").arg(scale,0,'g',8);
}
QString encodeDrawingSheet(const DrawingSheet &sheet,QByteArray &bytes){
    try{
        validate(sheet);QByteArray document;ok(encodeDrawingDocument(sheet.drawing,document));QJsonArray views,dimensions;
        for(const auto &view:sheet.views){QJsonArray features;for(auto id:view.features)features.append(QString::number(id));
            QJsonObject object{{"id",view.viewId.toString(QUuid::WithoutBraces)},{"title",view.title},{"position",pointJson(view.position)},{"features",features}};
            if(view.scaleSource){object.insert("scaleSource",int(*view.scaleSource));object.insert("customScale",*view.customScale);}
            if(view.interruption){const auto &b=*view.interruption;object.insert("interruption",QJsonObject{{"vertical",b.vertical},{"start",b.start},{"end",b.end},{"gap",b.gap}});}
            if(view.titleOffset)object.insert("titleOffset",pointJson(*view.titleOffset));
            if(view.showHiddenLines)object.insert("showHiddenLines",true);
            if(view.showMesh)object.insert("showMesh",true);
            if(view.showCylinderAxes)object.insert("showCylinderAxes",true);
            if(view.showCenterMarks)object.insert("showCenterMarks",true);
            if(view.showCenterLines)object.insert("showCenterLines",true);
            if(view.relation.parentId.isNull()&&!view.relation.hatch)object.insert("sectionHatch",false);
            const auto &r=view.relation;if(!r.parentId.isNull())object.insert("relation",QJsonObject{
                {"parent",r.parentId.toString(QUuid::WithoutBraces)},{"kind",int(r.kind)},{"side",int(r.side)},{"method",int(r.method)},
                {"aligned",r.aligned},{"cutStart",pointJson(r.cutStart)},{"cutEnd",pointJson(r.cutEnd)},{"reverse",r.reverse},{"hatch",r.hatch},{"label",r.label}});
            if(r.bend){auto relation=object["relation"].toObject();relation["bend"]=QJsonArray{r.bend->at,r.bend->angle};object["relation"]=relation;}
            if(r.step){auto relation=object["relation"].toObject();relation["step"]=QJsonArray{r.step->at,r.step->offset};if(!r.step->additional.empty()){QJsonArray extra;for(const auto &step:r.step->additional)extra.append(QJsonArray{step.at,step.offset});relation["additionalSteps"]=extra;}object["relation"]=relation;}
            if(r.kind==DrawingDerivedKind::Detail){auto relation=object["relation"].toObject();relation.insert("detailCenter",pointJson(r.detailCenter));relation.insert("detailRadius",r.detailRadius);if(!r.detailOutline.isEmpty()){QJsonArray outline;for(const auto &p:r.detailOutline)outline.append(pointJson(p));relation.insert("detailOutline",outline);}if(r.detailLabelOffset)relation.insert("detailLabelOffset",pointJson(*r.detailLabelOffset));if(r.detailLinked)relation.insert("detailLinked",true);object["relation"]=relation;}
            if(r.kind==DrawingDerivedKind::Auxiliary){auto relation=object["relation"].toObject();relation.insert("auxiliaryAngle",r.auxiliaryAngle);object["relation"]=relation;}
            views.append(object);}
        bool styled=false;
        for(const auto &dimension:sheet.dimensions){QJsonObject item{{"id",dimension.dimensionId.toString(QUuid::WithoutBraces)},{"position",pointJson(dimension.position)}};
            const auto &p=dimension.presentation;if(p.active()){styled=true;item.insert("presentation",QJsonObject{{"mode",int(p.mode)},{"upper",p.upper},{"lower",p.lower},{"decimals",p.decimals},{"prefix",p.prefix},{"suffix",p.suffix}});if(p.reverseArrows){auto style=item["presentation"].toObject();style.insert("reverseArrows",true);item["presentation"]=style;}if(p.numberingExcluded){auto style=item["presentation"].toObject();style.insert("numberingExcluded",true);item["presentation"]=style;}if(p.extensionSlant!=0){auto style=item["presentation"].toObject();style.insert("extensionSlant",p.extensionSlant);item["presentation"]=style;}}dimensions.append(item);}
        bool endpointWitness=false;
        for(const auto &d:sheet.drawing.dimensions)for(const auto &r:d.references)endpointWitness|=r.endpointWitness.has_value();
        for(const auto &a:sheet.axes)for(const auto &r:a.references)endpointWitness|=r.endpointWitness.has_value();
        for(const auto &n:sheet.annotations)if(n.reference)endpointWitness|=n.reference->endpointWitness.has_value();
        const auto drawingObject=QJsonDocument::fromJson(document).object();
        QJsonObject object{{"format","ForgeCAD.DrawingSheet"},{"schema",drawingObject["schema"].toInt()==17?33:drawingObject["schema"].toInt()==16?32:drawingObject["schema"].toInt()==15?31:sheet.titleBlock.customLayout?30:(!sheet.centerMarks.isEmpty()||std::any_of(sheet.drawing.views.cbegin(),sheet.drawing.views.cend(),[](const auto &v){return v.localSection.has_value();}))?29:std::any_of(sheet.annotations.cbegin(),sheet.annotations.cend(),[](const auto &n){return n.technical&&n.technical->kind==DrawingTechnicalKind::SurfaceTexture;})?28:endpointWitness?27:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.relation.detailLinked;})?26:(std::any_of(sheet.drawing.dimensions.cbegin(),sheet.drawing.dimensions.cend(),[](const auto &d){return d.measure==DrawingMeasure::ProfileRadius;})||sheet.style.arrowWidth!=0||std::any_of(sheet.dimensions.cbegin(),sheet.dimensions.cend(),[](const auto &d){return d.presentation.extensionSlant!=0;}))?25:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return !v.relation.detailOutline.isEmpty()||v.relation.detailLabelOffset.has_value();})?24:drawingUsesSheetScale(sheet)?23:sheet.dimensionNumbering.persistent?22:(sheet.dimensionNumbering.excludeParenthesized||std::any_of(sheet.dimensions.cbegin(),sheet.dimensions.cend(),[](const auto &d){return d.presentation.numberingExcluded;}))?21:sheet.dimensionNumbering.active()?20:std::any_of(sheet.annotations.cbegin(),sheet.annotations.cend(),[](const auto &n){return n.technical.has_value();})?19:std::any_of(sheet.drawing.dimensions.cbegin(),sheet.drawing.dimensions.cend(),[](const auto &d){return drawingOrdinate(d.measure);})?18:std::any_of(sheet.drawing.views.cbegin(),sheet.drawing.views.cend(),[](const auto &v){return v.bend.has_value();})?17:std::any_of(sheet.drawing.views.cbegin(),sheet.drawing.views.cend(),[](const auto &v){return v.step&&!v.step->additional.empty();})?16:std::any_of(sheet.drawing.views.cbegin(),sheet.drawing.views.cend(),[](const auto &v){return v.step.has_value();})?15:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.interruption.has_value();})?14:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.relation.kind==DrawingDerivedKind::Auxiliary;})?13:sheet.style.textLayoutActive()?12:(std::any_of(sheet.axes.cbegin(),sheet.axes.cend(),[](const auto &a){return a.endExtension.has_value();})||std::any_of(sheet.dimensions.cbegin(),sheet.dimensions.cend(),[](const auto &d){return d.presentation.reverseArrows;}))?11:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.relation.kind==DrawingDerivedKind::Detail;})?10:(sheet.style.extensionGap!=0||sheet.style.dimensionOffset!=0)?9:(sheet.style.active()||std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.titleOffset.has_value();}))?8:styled?7:!sheet.annotations.isEmpty()?6:drawingNeedsAxisSchema(sheet.drawing)?5:!sheet.axes.isEmpty()?4:(drawingNeedsSectionSchema(sheet.drawing)||std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return v.relation.parentId.isNull()&&!v.relation.hatch;}))?3:std::any_of(sheet.views.cbegin(),sheet.views.cend(),[](const auto &v){return !v.relation.parentId.isNull();})?2:1},{"title",sheet.title},
            {"size",QJsonArray{sheet.size.width(),sheet.size.height()}},{"drawing",drawingObject},
            {"views",views},{"dimensions",dimensions}};
        if(object["schema"].toInt()>=23)object.insert("sheetScale",sheet.scale);
        if(sheet.dimensionNumbering.active()){const auto &n=sheet.dimensionNumbering;object.insert("dimensionNumbering",QJsonObject{{"enabled",n.enabled},{"firstNumber",n.firstNumber},{"diameter",n.diameter},{"rowTolerance",n.rowTolerance}});if(n.excludeParenthesized){auto settings=object["dimensionNumbering"].toObject();settings.insert("excludeParenthesized",true);object["dimensionNumbering"]=settings;}}
        if(sheet.dimensionNumbering.persistent){const auto &n=sheet.dimensionNumbering;QJsonArray assignments,patterns;for(auto it=n.assignments.cbegin();it!=n.assignments.cend();++it)assignments.append(QJsonObject{{"id",it.key().toString(QUuid::WithoutBraces)},{"number",it.value()}});for(const auto &pattern:n.excludePatterns)patterns.append(pattern);
            object.insert("numberingAssignments",QJsonObject{{"primary",n.primaryDirection},{"secondary",n.secondaryDirection},{"firstDimension",n.firstDimension.toString(QUuid::WithoutBraces)},{"nextNumber",n.nextNumber},{"patterns",patterns},{"assignments",assignments}});}
        if(sheet.style.active()){const auto &s=sheet.style;object.insert("style",QJsonObject{{"fontFamily",s.fontFamily},{"dimensionHeight",s.dimensionHeight},{"viewTitleHeight",s.viewTitleHeight},{"arrowLength",s.arrowLength},{"arrow",int(s.arrow)},{"titleGap",s.titleGap},{"titleSnaps",s.titleSnaps}});if(s.extensionGap!=0||s.dimensionOffset!=0)object.insert("dimensionSpacing",QJsonObject{{"extensionGap",s.extensionGap},{"dimensionOffset",s.dimensionOffset}});}
        if(sheet.style.arrowWidth!=0){auto style=object["style"].toObject();style.insert("arrowWidth",sheet.style.arrowWidth);object["style"]=style;}
        if(sheet.style.textLayoutActive())object.insert("dimensionText",QJsonObject{{"orientation",int(sheet.style.dimensionTextOrientation)},{"position",int(sheet.style.dimensionTextPosition)},{"gap",sheet.style.dimensionTextGap}});
        if(!sheet.axes.isEmpty()){
            QByteArray encoded;ok(encodeDrawingDocument(axisSupportDocument(sheet),encoded));const auto support=QJsonDocument::fromJson(encoded).object();const auto definitions=support["dimensions"].toArray();QJsonArray axes;
            for(qsizetype i=0;i<sheet.axes.size();++i){const auto &a=sheet.axes[i];QJsonObject entry{{"definition",definitions[i]},{"kind",int(a.kind)},{"name",a.name},{"extension",a.extension},{"visible",a.visible}};if(a.endExtension)entry.insert("endExtension",*a.endExtension);axes.append(entry);}
            object.insert("axes",axes);object.insert("axisReferenceSchema",support["schema"]);
        }
        if(!sheet.annotations.isEmpty()){
            QByteArray encoded;ok(encodeDrawingDocument(annotationSupportDocument(sheet),encoded));const auto support=QJsonDocument::fromJson(encoded).object();const auto definitions=support["dimensions"].toArray();QJsonArray notes;qsizetype index=0;
            for(const auto &n:sheet.annotations){QJsonObject entry{{"id",n.id.toString(QUuid::WithoutBraces)},{"text",n.text},{"position",pointJson(n.position)},{"width",n.width},{"height",n.height}};if(n.reference)entry.insert("reference",definitions[index++]);
                if(n.technical){const auto &t=*n.technical;QJsonObject technical{{"kind",int(t.kind)}};if(t.kind==DrawingTechnicalKind::Datum)technical["label"]=t.label;
                    else if(t.kind==DrawingTechnicalKind::SurfaceTexture){const auto &s=*t.surfaceTexture;technical["parameter"]=int(s.parameter);technical["value"]=s.value;technical["removal"]=int(s.removal);technical["process"]=s.process;}
                    else{technical["characteristic"]=int(t.characteristic);technical["tolerance"]=t.tolerance;technical["diameter"]=t.diameter;QJsonArray datums;for(const auto &id:t.datums)datums.append(id.toString(QUuid::WithoutBraces));technical["datums"]=datums;}entry["technical"]=technical;}notes.append(entry);}
            object.insert("annotations",notes);if(index)object.insert("annotationReferenceSchema",support["schema"]);
        }
        if(!sheet.centerMarks.isEmpty()){
            QByteArray encoded;ok(encodeDrawingDocument(centerSupportDocument(sheet),encoded));const auto support=QJsonDocument::fromJson(encoded).object();const auto definitions=support["dimensions"].toArray();QJsonArray centers;
            for(qsizetype i=0;i<sheet.centerMarks.size();++i)centers.append(QJsonObject{{"definition",definitions[i]},{"axes",sheet.centerMarks[i].axes}});
            object.insert("centerMarks",centers);object.insert("centerReferenceSchema",support["schema"]);
        }
        const auto &block=sheet.titleBlock;if(block.visible||!block.code.isEmpty()||!block.organization.isEmpty()||!block.author.isEmpty()||!block.date.isEmpty())object.insert("titleBlock",QJsonObject{{"visible",block.visible},{"code",block.code},{"organization",block.organization},{"author",block.author},{"date",block.date}});
        if(block.customLayout){QJsonArray items;for(const auto &i:block.items){QJsonObject item{{"id",i.id.toString(QUuid::WithoutBraces)},{"kind",int(i.kind)},{"rect",QJsonArray{i.rect.x(),i.rect.y(),i.rect.width(),i.rect.height()}},{"text",i.text},{"textHeight",i.textHeight},{"lineWidth",i.lineWidth},{"bold",i.bold},{"alignment",i.alignment}};if(i.kind==DrawingFrameKind::Image)item.insert("imagePng",QString::fromLatin1(i.imagePng.toBase64()));items.append(item);}object.insert("frameItems",items);}
        if(sheet.revisionTable.visible||!sheet.revisionTable.notes.isEmpty()){
            QJsonArray notes;for(const auto &r:sheet.revisionTable.notes)notes.append(QJsonObject{{"checkinId",r.checkinId.toString(QUuid::WithoutBraces)},{"description",r.description},{"verifiedBy",r.verifiedBy}});
            object.insert("revisionTable",QJsonObject{{"visible",sheet.revisionTable.visible},{"notes",notes}});
        }
        auto prepared=QJsonDocument(object).toJson(QJsonDocument::Compact);
        require(prepared.size()<=8*1024*1024,"Foglio oltre i limiti del prototipo.");bytes=std::move(prepared);return {};
    }catch(const std::exception &error){return QString::fromUtf8(error.what());}
}
QString decodeDrawingSheet(const QByteArray &bytes,DrawingSheet &sheet){
    try{
        require(!bytes.isEmpty()&&bytes.size()<=8*1024*1024,"Dimensione del foglio non valida.");
        const auto json=QJsonDocument::fromJson(bytes);const auto object=json.object();
        require(json.isObject()&&object["format"].toString()==QLatin1String("ForgeCAD.DrawingSheet")&&(object["schema"].toInt(-1)==1||object["schema"].toInt(-1)==2||object["schema"].toInt(-1)==3||object["schema"].toInt(-1)==4||object["schema"].toInt(-1)==5||object["schema"].toInt(-1)==6||object["schema"].toInt(-1)==7||object["schema"].toInt(-1)==8||object["schema"].toInt(-1)==9||object["schema"].toInt(-1)==10||object["schema"].toInt(-1)==11||object["schema"].toInt(-1)==12||object["schema"].toInt(-1)==13||object["schema"].toInt(-1)==14||object["schema"].toInt(-1)==15||object["schema"].toInt(-1)==16||object["schema"].toInt(-1)==17||object["schema"].toInt(-1)==18||object["schema"].toInt(-1)==19||object["schema"].toInt(-1)==20||object["schema"].toInt(-1)==21||object["schema"].toInt(-1)==22||object["schema"].toInt(-1)==23||object["schema"].toInt(-1)==24||object["schema"].toInt(-1)==25||object["schema"].toInt(-1)==26||object["schema"].toInt(-1)==27||object["schema"].toInt(-1)==28||object["schema"].toInt(-1)==29||object["schema"].toInt(-1)==30||object["schema"].toInt(-1)==31||object["schema"].toInt(-1)==32||object["schema"].toInt(-1)==33),"Formato del foglio non supportato.");
        const int schema=object["schema"].toInt();
        require(schema>=31||(schema==30)==object.contains("frameItems"),"Layout del cartiglio incompatibile con lo schema del foglio.");
        require(schema>=33||object["drawing"].toObject()["schema"].toInt()<17,"Quote di distanza minima estranee allo schema del foglio.");
        require(schema>=32||object["drawing"].toObject()["schema"].toInt()<16,"Quote di distanza massima estranee allo schema del foglio.");
        require(schema>=31||object["drawing"].toObject()["schema"].toInt()<15,"Estremi apparenti estranei allo schema del foglio.");
        require(schema>=29||(!object.contains("centerMarks")&&!object.contains("centerReferenceSchema")&&object["drawing"].toObject()["schema"].toInt()<14&&object["axisReferenceSchema"].toInt()<14&&object["annotationReferenceSchema"].toInt()<14),"Centri selettivi o sezione locale estranei allo schema del foglio.");
        require(schema>=27||(object["drawing"].toObject()["schema"].toInt()<13&&object["axisReferenceSchema"].toInt()<13&&object["annotationReferenceSchema"].toInt()<13),"Testimoni degli estremi estranei allo schema del foglio.");
        require(schema>=25||object["drawing"].toObject()["schema"].toInt()<12,"Raggio del profilo estraneo allo schema del foglio.");
        require(schema>=18||object["drawing"].toObject()["schema"].toInt()<11,"Ordinate estranee allo schema del foglio.");
        require(schema>=17||object["drawing"].toObject()["schema"].toInt()<10,"Sezioni angolari estranee allo schema del foglio.");
        require(schema>=16||object["drawing"].toObject()["schema"].toInt()<9,"Gradini multipli estranei allo schema del foglio.");
        require(schema>=15||object["drawing"].toObject()["schema"].toInt()<8,"Sezioni a gradino estranee allo schema del foglio.");
        require(schema>=6||(!object.contains("annotations")&&!object.contains("annotationReferenceSchema")),"Annotazioni estranee allo schema dichiarato.");
        require(schema!=6||object.contains("annotations"),"Annotazioni del foglio assenti.");
        require(object.contains("axes")==object.contains("axisReferenceSchema"),"Metadati assi incompleti.");
        require(schema>=4||(!object.contains("axes")&&!object.contains("axisReferenceSchema")),"Assi estranei allo schema del foglio dichiarato.");
        require(object["title"].isString()&&object["drawing"].isObject()&&object["views"].isArray()&&object["dimensions"].isArray(),"Dati del foglio incompleti.");
        require(schema>=8||!object.contains("style"),"Stile estraneo allo schema del foglio.");
        require(schema>=9||!object.contains("dimensionSpacing"),"Distanze quote estranee allo schema del foglio.");
        require(schema!=9||object.contains("dimensionSpacing"),"Distanze quote assenti.");
        require(schema>=12||!object.contains("dimensionText"),"Posizione del testo quota estranea allo schema dichiarato.");
        require(schema!=12||object.contains("dimensionText"),"Impostazioni testo quota assenti.");
        require(schema>=20||!object.contains("dimensionNumbering"),"Numerazione quote estranea allo schema dichiarato.");
        require(schema!=20||object.contains("dimensionNumbering"),"Numerazione quote assente.");
        DrawingSheet prepared;
        require((schema>=23)==object.contains("sheetScale"),"Scala del foglio incompatibile con lo schema.");
        if(schema>=23){require(object["sheetScale"].isDouble(),"Scala del foglio assente o non numerica.");prepared.scale=object["sheetScale"].toDouble();}
        if(object.contains("dimensionNumbering")){
            require(object["dimensionNumbering"].isObject(),"Numerazione quote non valida.");const auto n=object["dimensionNumbering"].toObject();
            require(n.size()==4+int(n.contains("excludeParenthesized"))&&n["enabled"].isBool()&&n["firstNumber"].isDouble()&&n["firstNumber"].toDouble()==n["firstNumber"].toInt(-1)&&n["diameter"].isDouble()&&n["rowTolerance"].isDouble(),"Numerazione quote incompleta.");
            prepared.dimensionNumbering={n["enabled"].toBool(),n["firstNumber"].toInt(),n["diameter"].toDouble(),n["rowTolerance"].toDouble()};
            if(n.contains("excludeParenthesized")){require(schema>=21&&n["excludeParenthesized"].isBool(),"Esclusione quote tra parentesi incompatibile con lo schema.");prepared.dimensionNumbering.excludeParenthesized=n["excludeParenthesized"].toBool();}
        }
        require((schema>=22||!object.contains("numberingAssignments"))&&(schema!=22||object.contains("numberingAssignments")),"Schema assegnazioni badge incoerente.");
        if(object.contains("numberingAssignments")){require(object.contains("dimensionNumbering")&&object["numberingAssignments"].isObject(),"Assegnazioni badge mancanti.");const auto a=object["numberingAssignments"].toObject();require(a.size()==6&&a["patterns"].isArray()&&a["assignments"].isArray()&&a["firstDimension"].isString(),"Assegnazioni badge incomplete.");
            auto &n=prepared.dimensionNumbering;n.persistent=true;
            const auto integer=[&](const char *key){require(a[key].isDouble()&&a[key].toDouble()==a[key].toInt(-1),"Intero badge non valido.");return a[key].toInt();};
            n.primaryDirection=integer("primary");n.secondaryDirection=integer("secondary");n.nextNumber=integer("nextNumber");n.firstDimension=QUuid(a["firstDimension"].toString());require(!n.firstDimension.isNull()||a["firstDimension"].toString()==QUuid().toString(QUuid::WithoutBraces),"Prima quota non valida.");
            for(const auto &v:a["patterns"].toArray()){require(v.isString(),"Pattern non valido.");n.excludePatterns.append(v.toString());}
            for(const auto &v:a["assignments"].toArray()){require(v.isObject(),"Assegnazione non valida.");const auto entry=v.toObject();const auto id=readId(entry["id"]);require(entry.size()==2&&!n.assignments.contains(id)&&entry["number"].isDouble()&&entry["number"].toDouble()==entry["number"].toInt(-1),"Assegnazione duplicata o non valida.");n.assignments.insert(id,entry["number"].toInt());}
        }
        if(object.contains("style")){
            require(object["style"].isObject(),"Stile del foglio non valido.");const auto s=object["style"].toObject();
            require(s.size()==7+int(s.contains("arrowWidth"))&&s["fontFamily"].isString()&&s["titleSnaps"].isBool()&&s["arrow"].isDouble()&&s["arrow"].toDouble()==s["arrow"].toInt(-1),"Stile incompleto.");
            for(const auto key:{"dimensionHeight","viewTitleHeight","arrowLength","titleGap"})require(s[key].isDouble(),"Dimensioni dello stile assenti.");
            prepared.style={s["fontFamily"].toString(),s["dimensionHeight"].toDouble(),s["viewTitleHeight"].toDouble(),s["arrowLength"].toDouble(),s["titleGap"].toDouble(),DrawingArrowStyle(s["arrow"].toInt()),s["titleSnaps"].toBool()};
        }
        if(object["style"].toObject().contains("arrowWidth")){const auto width=object["style"].toObject()["arrowWidth"];require(schema>=25&&width.isDouble()&&width.toDouble()>0,"Base freccia incompatibile con lo schema.");prepared.style.arrowWidth=width.toDouble();}
        if(object.contains("dimensionSpacing")){
            require(object["dimensionSpacing"].isObject(),"Distanze quote non valide.");const auto spacing=object["dimensionSpacing"].toObject();
            require(spacing.size()==2&&spacing["extensionGap"].isDouble()&&spacing["dimensionOffset"].isDouble(),"Distanze quote incomplete.");
            prepared.style.extensionGap=spacing["extensionGap"].toDouble();prepared.style.dimensionOffset=spacing["dimensionOffset"].toDouble();
        }
        if(object.contains("dimensionText")){
            require(object["dimensionText"].isObject(),"Impostazioni testo quota non valide.");const auto text=object["dimensionText"].toObject();
            require(text.size()==3&&text["orientation"].isDouble()&&text["orientation"].toDouble()==text["orientation"].toInt(-1)&&text["position"].isDouble()&&text["position"].toDouble()==text["position"].toInt(-1)&&text["gap"].isDouble(),"Impostazioni testo quota incomplete.");
            prepared.style.dimensionTextOrientation=DrawingTextOrientation(text["orientation"].toInt());prepared.style.dimensionTextPosition=DrawingTextPosition(text["position"].toInt());prepared.style.dimensionTextGap=text["gap"].toDouble();
        }
        prepared.title=object["title"].toString();const auto size=readPoint(object["size"]);prepared.size=QSizeF(size.x(),size.y());
        if(object.contains("titleBlock")){require(object["titleBlock"].isObject(),"Cartiglio non valido.");const auto block=object["titleBlock"].toObject();require(block["visible"].isBool(),"Visibilita' del cartiglio non valida.");
            for(const auto &key:{"code","organization","author","date"})require(block[key].isString(),"Dati del cartiglio incompleti.");
            prepared.titleBlock={block["visible"].toBool(),block["code"].toString(),block["organization"].toString(),block["author"].toString(),block["date"].toString()};}
        if(object.contains("frameItems")){
            require(object["frameItems"].isArray()&&object["frameItems"].toArray().size()<=256,"Elementi del cartiglio non validi.");prepared.titleBlock.customLayout=true;
            for(const auto &value:object["frameItems"].toArray()){
                require(value.isObject(),"Elemento del cartiglio non valido.");const auto o=value.toObject();DrawingFrameItem i;i.id=readId(o["id"]);
                require(o["kind"].isDouble()&&o["kind"].toDouble()==o["kind"].toInt(-1)&&o["kind"].toInt(-1)>=0&&o["kind"].toInt(-1)<=3&&o["rect"].isArray()&&o["rect"].toArray().size()==4,"Tipo o rettangolo del cartiglio non valido.");
                const auto a=o["rect"].toArray();for(const auto &v:a)require(v.isDouble(),"Coordinate del cartiglio non numeriche.");
                require(o["text"].isString()&&o["textHeight"].isDouble()&&o["lineWidth"].isDouble()&&o["bold"].isBool()&&o["alignment"].isDouble()&&o["alignment"].toDouble()==o["alignment"].toInt(-1),"Stile del cartiglio incompleto.");
                i.kind=DrawingFrameKind(o["kind"].toInt());i.rect={a[0].toDouble(),a[1].toDouble(),a[2].toDouble(),a[3].toDouble()};i.text=o["text"].toString();i.textHeight=o["textHeight"].toDouble();i.lineWidth=o["lineWidth"].toDouble();i.bold=o["bold"].toBool();i.alignment=o["alignment"].toInt();
                if(o.contains("imagePng")){require(i.kind==DrawingFrameKind::Image&&o["imagePng"].isString()&&o["imagePng"].toString().size()<=6*1024*1024,"Logo del cartiglio non valido.");const auto encoded=o["imagePng"].toString().toLatin1();const auto decoded=QByteArray::fromBase64Encoding(encoded,QByteArray::AbortOnBase64DecodingErrors);require(bool(decoded),"Codifica del logo non valida.");i.imagePng=decoded.decoded;}
                prepared.titleBlock.items.append(std::move(i));
            }
        }
        if(object.contains("revisionTable")){
            require(object["revisionTable"].isObject(),"Tabella revisioni non valida.");const auto table=object["revisionTable"].toObject();require(table["visible"].isBool()&&table["notes"].isArray()&&table["notes"].toArray().size()<=1000,"Dati della tabella revisioni non validi.");prepared.revisionTable.visible=table["visible"].toBool();
            for(const auto &value:table["notes"].toArray()){require(value.isObject(),"Riga revisioni non valida.");const auto row=value.toObject();require(row["description"].isString()&&row["verifiedBy"].isString(),"Testo della revisione non valido.");prepared.revisionTable.notes.append({readId(row["checkinId"]),row["description"].toString(),row["verifiedBy"].toString()});}
        }
        ok(decodeDrawingDocument(QJsonDocument(object["drawing"].toObject()).toJson(QJsonDocument::Compact),prepared.drawing));
        require(!drawingNeedsAxisSchema(prepared.drawing)||object["schema"].toInt()>=5,"Quote sugli assi estranee allo schema del foglio.");
        if(schema==4||object.contains("axes")){
            require(object["axes"].isArray()&&object["axes"].toArray().size()<=10000,"Elenco assi non valido.");
            const auto refSchema=object["axisReferenceSchema"].toDouble(-1);require(refSchema==3||refSchema==4||refSchema==6||refSchema==7||refSchema==8||refSchema==9||refSchema==10||refSchema==11||refSchema==13||refSchema==14,"Schema degli agganci degli assi non valido.");
            auto support=object["drawing"].toObject();support["schema"]=refSchema;QJsonArray views,definitions;
            const auto originalViews=support["views"].toArray();
            for(qsizetype i=0;i<originalViews.size();++i){auto v=originalViews[i].toObject();v["kind"]=int(prepared.drawing.views[std::size_t(i)].kind);v["sectionReferences"]=prepared.drawing.views[std::size_t(i)].sectionReferences;
                if(refSchema>=4)v["sectionStyle"]=int(prepared.drawing.views[std::size_t(i)].sectionStyle);else v.remove("sectionStyle");views.append(v);}
            for(const auto &value:object["axes"].toArray()){
                require(value.isObject(),"Asse non valido.");const auto a=value.toObject();const double kind=a["kind"].toDouble(-1);require((kind==0||kind==1)&&a["name"].isString()&&a["extension"].isDouble()&&a["visible"].isBool()&&a["definition"].isObject(),"Dati dell'asse incompleti.");
                DrawingAxis axis;axis.kind=DrawingAxisKind(int(kind));axis.name=a["name"].toString();axis.extension=a["extension"].toDouble();axis.visible=a["visible"].toBool();if(a.contains("endExtension")){require(schema>=11&&a["endExtension"].isDouble(),"Prolungamento asimmetrico incompatibile con lo schema.");axis.endExtension=a["endExtension"].toDouble();}prepared.axes.append(axis);definitions.append(a["definition"]);
            }
            support["views"]=views;support["dimensions"]=definitions;DrawingDocument references;ok(decodeDrawingDocument(QJsonDocument(support).toJson(QJsonDocument::Compact),references));
            for(qsizetype i=0;i<prepared.axes.size();++i){const auto &d=references.dimensions[std::size_t(i)];require(d.measure==DrawingMeasure::Distance&&d.angleSides==0&&d.decimals==2,"Record degli agganci dell'asse incoerente.");auto &axis=prepared.axes[i];axis.id=d.id;axis.viewId=d.viewId;axis.references=d.references;}
        }
        if(object.contains("annotations")){
            require(object["annotations"].isArray()&&object["annotations"].toArray().size()<=10000,"Elenco note non valido.");
            QJsonArray definitions;QVector<qsizetype> attached;
            for(const auto &value:object["annotations"].toArray()){
                require(value.isObject(),"Nota non valida.");const auto n=value.toObject();require(n["text"].isString()&&n["width"].isDouble()&&n["height"].isDouble(),"Dati della nota incompleti.");
                DrawingAnnotation note;note.id=readId(n["id"]);note.text=n["text"].toString();note.position=readPoint(n["position"]);note.width=n["width"].toDouble();note.height=n["height"].toDouble();
                if(n.contains("technical")){require(schema>=19&&n["technical"].isObject(),"Annotazione strutturata estranea allo schema del foglio.");const auto t=n["technical"].toObject();const auto kind=t["kind"].toDouble(-1);require(kind==0||kind==1||(kind==2&&schema>=28),"Tipo di annotazione tecnica non valido.");DrawingTechnicalAnnotation technical;technical.kind=DrawingTechnicalKind(int(kind));
                    if(kind==0){require(t.size()==2&&t["label"].isString(),"Identificatore datum incompleto.");technical.label=t["label"].toString();}
                    else if(kind==2){const auto parameter=t["parameter"].toDouble(-1),removal=t["removal"].toDouble(-1);
                        require(t.size()==5&&(parameter==0||parameter==1)&&(removal==0||removal==1||removal==2)&&t["value"].isDouble()&&t["process"].isString(),"Rugosità strutturata incompleta.");
                        technical.surfaceTexture=DrawingSurfaceTexture{DrawingRoughnessParameter(int(parameter)),t["value"].toDouble(),DrawingMaterialRemoval(int(removal)),t["process"].toString()};}
                    else{const auto c=t["characteristic"].toDouble(-1);require(t.size()==5&&c>=0&&c<=5&&c==std::floor(c)&&t["tolerance"].isDouble()&&t["diameter"].isBool()&&t["datums"].isArray()&&t["datums"].toArray().size()<=3,"Cartiglio geometrico incompleto.");technical.characteristic=DrawingGeometricCharacteristic(int(c));technical.tolerance=t["tolerance"].toDouble();technical.diameter=t["diameter"].toBool();for(const auto &id:t["datums"].toArray())technical.datums.append(readId(id));}note.technical=technical;}
                if(n.contains("reference")){require(n["reference"].isObject(),"Aggancio del richiamo non valido.");definitions.append(n["reference"]);attached.append(prepared.annotations.size());}prepared.annotations.append(note);
            }
            require(!definitions.isEmpty()==object.contains("annotationReferenceSchema"),"Schema degli agganci delle note incoerente.");
            if(!definitions.isEmpty()){
                const double rs=object["annotationReferenceSchema"].toDouble(-1);require(rs==3||rs==4||rs==5||rs==6||rs==7||rs==8||rs==9||rs==10||rs==11||rs==12||rs==13||rs==14,"Schema degli agganci delle note non supportato.");
                auto support=object["drawing"].toObject();support["schema"]=rs;support["dimensions"]=definitions;
                QJsonArray supportViews;const auto sourceViews=support["views"].toArray();
                for(qsizetype i=0;i<sourceViews.size();++i){auto v=sourceViews[i].toObject();const auto &original=prepared.drawing.views[std::size_t(i)];v["kind"]=int(original.kind);v["sectionReferences"]=original.sectionReferences;
                    require(rs>=4||original.sectionStyle==DrawingSectionStyle::Removed,"Schema degli agganci incompatibile con la sezione.");if(rs>=4)v["sectionStyle"]=int(original.sectionStyle);else v.remove("sectionStyle");supportViews.append(v);}
                support["views"]=supportViews;
                DrawingDocument refs;ok(decodeDrawingDocument(QJsonDocument(support).toJson(QJsonDocument::Compact),refs));
                for(qsizetype i=0;i<attached.size();++i){auto &n=prepared.annotations[attached[i]];const auto &d=refs.dimensions[std::size_t(i)];require(d.id==n.id&&d.measure==DrawingMeasure::SectionLength&&d.references.size()==1&&d.decimals==2&&d.angleSides==0,"Record degli agganci della nota incoerente.");n.viewId=d.viewId;n.reference=d.references[0];}
            }
        }
        if(object.contains("centerMarks")){
            require(schema>=29&&object["centerMarks"].isArray()&&object["centerMarks"].toArray().size()<=10000&&object["centerReferenceSchema"].isDouble(),"Elenco centri non valido.");
            auto support=object["drawing"].toObject();const int rs=object["centerReferenceSchema"].toInt(-1);
            require(rs<=14,"Schema degli agganci dei centri non supportato.");
            support["schema"]=rs;QJsonArray definitions;
            for(const auto &entry:object["centerMarks"].toArray()){
                require(entry.isObject()&&entry.toObject()["definition"].isObject()&&entry.toObject()["axes"].isBool(),"Record centro incompleto.");
                DrawingCenterMark mark;mark.axes=entry.toObject()["axes"].toBool();prepared.centerMarks.append(mark);definitions.append(entry.toObject()["definition"]);
            }
            support["dimensions"]=definitions;QJsonArray supportViews;
            for(qsizetype i=0;i<support["views"].toArray().size();++i){auto v=support["views"].toArray()[i].toObject();const auto &original=prepared.drawing.views[std::size_t(i)];v["kind"]=int(original.kind);v["sectionReferences"]=original.sectionReferences;if(rs>=4)v["sectionStyle"]=int(original.sectionStyle);else v.remove("sectionStyle");supportViews.append(v);}
            support["views"]=supportViews;DrawingDocument references;ok(decodeDrawingDocument(QJsonDocument(support).toJson(QJsonDocument::Compact),references));
            for(qsizetype i=0;i<prepared.centerMarks.size();++i){auto &mark=prepared.centerMarks[i];const auto &d=references.dimensions[std::size_t(i)];require(d.measure==DrawingMeasure::SectionLength&&d.references.size()==1&&d.references[0].role==DrawingPointRole::Curve,"Aggancio del centro incoerente.");mark.id=d.id;mark.viewId=d.viewId;mark.reference=d.references[0];}
        }else require(!object.contains("centerReferenceSchema"),"Schema centri senza elenco.");
        require(object["views"].toArray().size()<=10000&&object["dimensions"].toArray().size()<=10000,"Troppi elementi nel foglio.");
        for(const auto &value:object["views"].toArray()){
            require(value.isObject(),"Vista del foglio non valida.");const auto view=value.toObject();DrawingViewLayout layout;
            layout.viewId=readId(view["id"]);require(view["title"].isString()&&view["features"].isArray(),"Vista senza titolo o sorgenti.");
            layout.title=view["title"].toString();layout.position=readPoint(view["position"]);
            if(view.contains("interruption")){
                require(schema>=14&&view["interruption"].isObject(),"Interruzione estranea allo schema dichiarato.");const auto b=view["interruption"].toObject();
                require(b.size()==4&&b["vertical"].isBool()&&b["start"].isDouble()&&b["end"].isDouble()&&b["gap"].isDouble(),"Parametri interruzione incompleti.");
                layout.interruption=DrawingViewBreak{b["vertical"].toBool(),b["start"].toDouble(),b["end"].toDouble(),b["gap"].toDouble()};
            }
            if(view.contains("titleOffset")){require(schema>=8,"Posizione del titolo estranea allo schema dichiarato.");layout.titleOffset=readPoint(view["titleOffset"]);}
            require(!view.contains("showHiddenLines")||view["showHiddenLines"].isBool(),"Visibilita' delle linee nascoste non valida.");layout.showHiddenLines=view["showHiddenLines"].toBool(false);
            require(!view.contains("showMesh")||view["showMesh"].isBool(),"Visibilita' della mesh non valida.");layout.showMesh=view["showMesh"].toBool(false);
            for(const auto key:{"showCenterMarks","showCenterLines","showCylinderAxes"})require(!view.contains(key)||view[key].isBool(),"Visibilita' di assi/centri non valida.");
            layout.showCylinderAxes=view["showCylinderAxes"].toBool(false);
            layout.showCenterMarks=view["showCenterMarks"].toBool(false);layout.showCenterLines=view["showCenterLines"].toBool(false);
            const auto features=view["features"].toArray();require(features.size()<=10000,"Troppe sorgenti nella vista.");
            for(const auto &feature:features){require(feature.isString(),"ID sorgente non valido.");bool valid=false;const auto id=feature.toString().toULongLong(&valid);require(valid,"ID sorgente non valido.");layout.features.append(id);}
            if(view.contains("relation")){
                require(object["schema"].toInt()>=2&&view["relation"].isObject(),"Relazione della vista non supportata dal formato.");
                const auto r=view["relation"].toObject();layout.relation.parentId=readId(r["parent"]);
                const auto integer=[&](const char *key,int lo,int hi){const auto value=r[key];const double number=value.toDouble(-100);require(value.isDouble()&&number==std::floor(number)&&number>=lo&&number<=hi,"Enumerazione della relazione non valida.");return int(number);};
                layout.relation.kind=DrawingDerivedKind(integer("kind",1,schema>=13?4:schema>=10?3:2));layout.relation.side=DrawingProjectionSide(integer("side",0,3));layout.relation.method=DrawingProjectionMethod(integer("method",0,1));
                for(const auto key:{"aligned","reverse","hatch"})require(r[key].isBool(),"Opzione della relazione non valida.");
                require(r["label"].isString(),"Identificativo della sezione assente.");
                layout.relation.aligned=r["aligned"].toBool();layout.relation.reverse=r["reverse"].toBool();layout.relation.hatch=r["hatch"].toBool();layout.relation.label=r["label"].toString();
                if(r.contains("bend")){require(schema>=17&&r["bend"].isArray(),"Sezione angolare estranea allo schema del foglio.");const auto a=r["bend"].toArray();require(a.size()==2&&a[0].isDouble()&&a[1].isDouble(),"Sezione angolare incompleta.");layout.relation.bend=DrawingSectionBend{a[0].toDouble(),a[1].toDouble()};}
                if(r.contains("step")){require(schema>=15&&r["step"].isArray(),"Gradino estraneo allo schema del foglio.");const auto a=r["step"].toArray();require(a.size()==2&&a[0].isDouble()&&a[1].isDouble(),"Gradino incompleto.");layout.relation.step=DrawingSectionStep{a[0].toDouble(),a[1].toDouble()};}
                if(r.contains("additionalSteps")){require(schema>=16&&layout.relation.step&&r["additionalSteps"].isArray(),"Gradini multipli estranei allo schema del foglio.");const auto extra=r["additionalSteps"].toArray();require(!extra.isEmpty()&&extra.size()<32,"Numero di gradini non valido.");for(const auto &entry:extra){require(entry.isArray(),"Gradino non valido.");const auto a=entry.toArray();require(a.size()==2&&a[0].isDouble()&&a[1].isDouble(),"Gradino incompleto.");layout.relation.step->additional.push_back({a[0].toDouble(),a[1].toDouble()});}}
                layout.relation.cutStart=readPoint(r["cutStart"]);layout.relation.cutEnd=readPoint(r["cutEnd"]);
                if(layout.relation.kind==DrawingDerivedKind::Detail){require(schema>=10&&r["detailRadius"].isDouble(),"Parametri dettaglio mancanti o schema incompatibile.");layout.relation.detailCenter=readPoint(r["detailCenter"]);layout.relation.detailRadius=r["detailRadius"].toDouble();
                    if(r.contains("detailOutline")){require(schema>=24&&r["detailOutline"].isArray(),"Contorno dettaglio estraneo allo schema.");const auto outline=r["detailOutline"].toArray();require(outline.size()>=3&&outline.size()<=4096,"Numero di vertici dettaglio non valido.");for(const auto &p:outline)layout.relation.detailOutline.append(readPoint(p));}
                    if(r.contains("detailLinked")){require(schema>=26&&r["detailLinked"].isBool(),"Collegamento dettaglio estraneo allo schema.");layout.relation.detailLinked=r["detailLinked"].toBool();}
                    if(r.contains("detailLabelOffset")){require(schema>=24,"Posizione lettera estranea allo schema.");layout.relation.detailLabelOffset=readPoint(r["detailLabelOffset"]);}}
                else require(!r.contains("detailLinked")&&!r.contains("detailOutline")&&!r.contains("detailLabelOffset")&&!r.contains("detailCenter")&&!r.contains("detailRadius"),"Parametri dettaglio estranei alla relazione.");
                if(layout.relation.kind==DrawingDerivedKind::Auxiliary){require(schema>=13&&r["auxiliaryAngle"].isDouble(),"Direzione ausiliaria mancante o schema incompatibile.");layout.relation.auxiliaryAngle=r["auxiliaryAngle"].toDouble();}
                else require(!r.contains("auxiliaryAngle"),"Direzione ausiliaria estranea alla relazione.");
            }
            if(view.contains("sectionHatch")){require(object["schema"].toInt()>=3&&view["sectionHatch"].isBool()&&layout.relation.parentId.isNull(),"Tratteggio indipendente non valido.");layout.relation.hatch=view["sectionHatch"].toBool();}
            require(view.contains("scaleSource")==view.contains("customScale"),"Impostazioni scala vista incomplete.");
            if(view.contains("scaleSource")){
                const double mode=view["scaleSource"].toDouble(-1);
                require(schema>=23&&view["scaleSource"].isDouble()&&mode==std::floor(mode)&&mode>=0&&mode<=2&&view["customScale"].isDouble(),"Sorgente della scala non valida o estranea allo schema.");
                layout.scaleSource=DrawingScaleSource(int(mode));layout.customScale=view["customScale"].toDouble();
            }
            prepared.views.append(std::move(layout));
        }
        for(const auto &value:object["dimensions"].toArray()){require(value.isObject(),"Quota del foglio non valida.");const auto dimension=value.toObject();
            DrawingDimensionLayout layout{readId(dimension["id"]),readPoint(dimension["position"])};
            if(dimension.contains("presentation")){
                require(schema>=7&&dimension["presentation"].isObject(),"Presentazione della quota estranea allo schema dichiarato.");const auto p=dimension["presentation"].toObject();
                require(p.size()==6+int(p.contains("reverseArrows"))+int(p.contains("numberingExcluded"))+int(p.contains("extensionSlant"))&&p["mode"].isDouble()&&p["mode"].toDouble()==p["mode"].toInt(-1)&&p["decimals"].isDouble()&&p["decimals"].toDouble()==p["decimals"].toInt(-1)&&p["upper"].isDouble()&&p["lower"].isDouble()&&p["prefix"].isString()&&p["suffix"].isString(),"Presentazione della quota incompleta.");
                layout.presentation={DrawingToleranceMode(p["mode"].toInt()),p["upper"].toDouble(),p["lower"].toDouble(),p["decimals"].toInt(),p["prefix"].toString(),p["suffix"].toString()};
                if(p.contains("reverseArrows")){require(schema>=11&&p["reverseArrows"].isBool(),"Verso frecce incompatibile con lo schema.");layout.presentation.reverseArrows=p["reverseArrows"].toBool();}
                if(p.contains("numberingExcluded")){require(schema>=21&&p["numberingExcluded"].isBool(),"Esclusione badge incompatibile con lo schema.");layout.presentation.numberingExcluded=p["numberingExcluded"].toBool();}if(p.contains("extensionSlant")){require(schema>=25&&p["extensionSlant"].isDouble(),"Inclinazione richiami estranea allo schema.");layout.presentation.extensionSlant=p["extensionSlant"].toDouble();}
            }prepared.dimensions.append(layout);}
        require(object["schema"].toInt()>=3||!drawingNeedsSectionSchema(prepared.drawing),"Sezione estesa non prevista dallo schema del foglio.");
        require(schema!=11||std::any_of(prepared.axes.cbegin(),prepared.axes.cend(),[](const auto &a){return a.endExtension.has_value();})||std::any_of(prepared.dimensions.cbegin(),prepared.dimensions.cend(),[](const auto &d){return d.presentation.reverseArrows;}),"Metadati di presentazione schema11 assenti.");
        require(schema!=21||prepared.dimensionNumbering.excludeParenthesized||std::any_of(prepared.dimensions.cbegin(),prepared.dimensions.cend(),[](const auto &d){return d.presentation.numberingExcluded;}),"Metadati di esclusione badge schema21 assenti.");
        require(schema!=25||prepared.style.arrowWidth!=0||std::any_of(prepared.dimensions.cbegin(),prepared.dimensions.cend(),[](const auto &d){return d.presentation.extensionSlant!=0;})||std::any_of(prepared.drawing.dimensions.cbegin(),prepared.drawing.dimensions.cend(),[](const auto &d){return d.measure==DrawingMeasure::ProfileRadius;}),"Metadati schema25 assenti.");
        validate(prepared);sheet=std::move(prepared);return {};
    }catch(const std::exception &error){return QString::fromUtf8(error.what());}
}
}
