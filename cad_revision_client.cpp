#include "cad_revision_client_internal.h"

namespace ForgeCad {
namespace {
using namespace RevisionClientDetail;
bool finish(const Context &c,DocumentState &working,RevisionStore &store,RevisionRecord &record,bool bodies,
            const DocumentFileLock *lock) {
    NativeRevisionSession session;RevisionCheckinRequest request;
    ok(decodeNativeRevisionOperation(readFile(c.pendingPath,256*1024*1024+128*1024+16),session,request));
    require(request.checkout.documentId==working.version.documentId
            && (working.baseCheckinId==request.checkout.baseCheckinId || working.baseCheckinId==request.checkinId),
            QStringLiteral("Il check-in pendente appartiene a un'altra copia o base di lavoro."));
    session.archiveDirectory=c.paths.revisions;validateArchive(store,session);
    const auto status=readStatus(c,identityOf(working));
    if(status.hasSession) require(status.session.checkout.token==request.checkout.token
                                  && status.phase!=WorkspaceCheckoutPhase::Canceling,
                                  QStringLiteral("La sessione locale e' diversa dall'operazione pendente."));
    DocumentState archived;ok(decodeDocument(request.payload,archived));
    auto current=working;current.version.checkinId=request.checkinId;current.baseCheckinId=request.checkout.baseCheckinId;
    QByteArray currentDefinition,archivedDefinition;ok(encodeDocument(current,currentDefinition,false));ok(encodeDocument(archived,archivedDefinition,false));
    const bool matches=currentDefinition==archivedDefinition;
    archived.version.checkinId=QUuid{};
    RevisionRecord receipt;ok(publishNativeCheckin(store,request,archived,session,receipt));
    // La ricevuta aggiorna soltanto la base. Modifiche successive restano locali.
    working.baseCheckinId=receipt.version.checkinId;record=receipt;
    const auto error=saveDocumentFile(c.file,working,bodies,lock);
    require(error.isEmpty(),QStringLiteral("Check-in archiviato; aggiornamento della copia di lavoro da completare: %1").arg(error));
    // La richiesta resta recuperabile anche se il processo si interrompe dopo
    // la rimozione della sessione e prima della rimozione del pendente.
    removeFile(c.sessionPath);removeFile(c.pendingPath);return matches;
}
}
QString workspaceDocumentEditAccess(const QString &path,const DocumentVersion &version,
                                   const QUuid &baseCheckinId,WorkspaceEditAccess &access) {
    access={};
    bool temporarilyBusy=false;
    try {
        if(!version.checkinId.isNull()) {
            access.reason=QStringLiteral("Copia storica in sola lettura. Usare Salva con nome per una copia indipendente.");return {};
        }
        const bool hasBase=!baseCheckinId.isNull();
        if(path.isEmpty()) {
            require(!hasBase,QStringLiteral("Workspace della revisione assente."));access.readOnly=false;return {};
        }
        WorkspacePaths paths;ok(locateDocumentWorkspace(path,paths));
        if(paths.workspaceId.isNull()) {
            require(!hasBase&&!QFileInfo::exists(paths.metadata),QStringLiteral("Workspace delle revisioni assente o incompleto."));
            access.readOnly=false;return {};
        }
        const Identity identity{version,baseCheckinId};const auto c=context(path,identity);
        const auto status=readStatus(c,identity);RevisionStore store(paths.revisions);
        QVector<RevisionDocumentInfo> documents;ok(store.documents(documents,&temporarilyBusy));
        const RevisionDocumentInfo *registered=nullptr;
        for(const auto &document:documents)if(document.documentId==version.documentId){registered=&document;break;}
        require(!hasBase||(registered&&!registered->headCheckinId.isNull()),QStringLiteral("Documento archiviato non trovato nel workspace."));
        if(status.hasPending) {access.reason=QStringLiteral("Check-in pendente: completare l'operazione prima di modificare il documento.");return {};}
        if(status.hasSession) {
            if(status.phase!=WorkspaceCheckoutPhase::Active) {access.reason=QStringLiteral("Prenotazione da completare prima di modificare il documento.");return {};}
            validateArchive(store,status.session,&temporarilyBusy);
            const auto &expected=status.session.checkout;RevisionCheckout live;
            ok(store.resumeCheckout(version.documentId,expected.token,live,&temporarilyBusy));
            require(live.documentId==version.documentId&&live.baseCheckinId==baseCheckinId
                    &&live.baseCheckinId==expected.baseCheckinId&&live.owner==expected.owner
                    &&live.createdUtc==expected.createdUtc,QStringLiteral("Prenotazione e copia di lavoro non corrispondono."));
            access.readOnly=false;return {};
        }
        if(hasBase||(registered&&!registered->headCheckinId.isNull())||(registered&&registered->checkedOut)) {
            access.reason=registered&&registered->checkedOut
                ?QStringLiteral("Sola lettura: check-out assegnato a %1. Questa copia non possiede la prenotazione.").arg(registered->checkoutOwner)
                :QStringLiteral("Sola lettura: eseguire il check-out per modificare il documento.");
            return {};
        }
        access.readOnly=false;return {};
    } catch(const std::exception &error) {
        access.temporarilyUnavailable=temporarilyBusy;
        access.reason=QStringLiteral("Sola lettura: stato revisioni non verificato. %1").arg(QString::fromUtf8(error.what()));return access.reason;
    }
}
QString nextWorkspaceRevisionLabel(const QString &path,const QUuid &documentId,QString &label) {
    WorkspacePaths paths;const auto error=locateDocumentWorkspace(path,paths);if(!error.isEmpty())return error;
    return RevisionStore(paths.revisions).nextTechnicalRevision(documentId,label);
}
QString workspaceRevisionStatus(const QString &path,const DocumentState &working,WorkspaceRevisionStatus &status) {
    try { const auto c=context(path,identityOf(working));auto prepared=readStatus(c,identityOf(working));status=std::move(prepared);return {}; }
    catch(const std::exception &error){return QString::fromUtf8(error.what());}
}
QString checkoutWorkspaceDocument(const QString &path,const DocumentState &working,const QString &owner) {
    return RevisionClientDetail::checkoutDocument(path,RevisionClientDetail::identityOf(working),owner,QStringLiteral("model"));
}
QString cancelWorkspaceCheckout(const QString &path,const DocumentState &working) {
    return RevisionClientDetail::cancelDocumentCheckout(path,RevisionClientDetail::identityOf(working));
}
QString checkinWorkspaceDocument(const QString &path,DocumentState &working,const QString &revision,const QString &comment,
                                RevisionRecord &record,bool bodies,const DocumentFileLock *documentLock) {
    try {
        const auto c=context(path,identityOf(working));QLockFile lock(c.lockPath);lock.setStaleLockTime(0);
        require(lock.tryLock(0),QStringLiteral("Operazione sul documento gia' in corso; riprovare."));
        auto status=readStatus(c,identityOf(working));require(!status.hasPending,QStringLiteral("Esiste gia' un check-in pendente: completarlo prima di crearne un altro."));
        require(status.hasSession,QStringLiteral("Eseguire prima il check-out del documento."));
        RevisionStore store(c.paths.revisions);reserve(c,identityOf(working),status,store);
        QString label=revision.trimmed();if(label.isEmpty())ok(store.nextTechnicalRevision(working.version.documentId,label));
        ok(store.validateTechnicalRevision(working.version.documentId,label));
        RevisionCheckinRequest request;ok(prepareNativeCheckin(working,status.session,label,comment,request));
        QByteArray bytes;ok(encodeNativeRevisionOperation(status.session,request,bytes));writeAtomic(c.pendingPath,bytes);
        finish(c,working,store,record,bodies,documentLock);return {};
    } catch(const std::exception &error){return QString::fromUtf8(error.what());}
}
QString completeWorkspaceCheckin(const QString &path,DocumentState &working,RevisionRecord &record,bool &matchesWorking,
                                bool bodies,const DocumentFileLock *documentLock) {
    try {
        const auto c=context(path,identityOf(working));QLockFile lock(c.lockPath);lock.setStaleLockTime(0);
        require(lock.tryLock(0),QStringLiteral("Operazione sul documento gia' in corso; riprovare."));
        RevisionStore store(c.paths.revisions);const bool matches=finish(c,working,store,record,bodies,documentLock);
        matchesWorking=matches;return {};
    } catch(const std::exception &error){return QString::fromUtf8(error.what());}
}
QString workspaceDocumentHistory(const QString &path,const DocumentState &working,QVector<RevisionRecord> &records) {
    return RevisionClientDetail::documentHistory(path,RevisionClientDetail::identityOf(working),records);
}
}
