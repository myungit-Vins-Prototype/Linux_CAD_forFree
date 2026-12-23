#include "cad_display_cache.h"
#include "cad_render_metrics.h"
#include "cad_mesh_upload_budget.h"
#include "cad_gpu_mesh.h"
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFramebufferObject>
#include <QSurfaceFormat>
#include <iostream>
#include <memory>
#include <stdexcept>

static void require(bool ok,const char *message) {if(!ok)throw std::runtime_error(message);}
static BodyDisplay triangles(int count) {
    BodyDisplay display;
    for(int i=0;i<count;++i) {
        display.vertices.append(QVector3D(0,0,0));display.vertices.append(QVector3D(1,0,0));display.vertices.append(QVector3D(0,1,0));
        for(int k=0;k<3;++k)display.normals.append(QVector3D(0,0,1));
    }
    return display;
}
int main(int argc,char **argv) {
    QSurfaceFormat format;format.setVersion(3,3);format.setProfile(QSurfaceFormat::CoreProfile);QSurfaceFormat::setDefaultFormat(format);
    QGuiApplication app(argc,argv);const bool gl=app.arguments().contains("--gl");
    QOpenGLContext context;QOffscreenSurface surface;
    if(gl) {
        context.setFormat(format);
        if(!context.create()){std::cout<<"SKIP contesto GL non disponibile\n";return 77;}
        surface.setFormat(context.format());surface.create();
        if(!context.makeCurrent(&surface)){std::cout<<"SKIP superficie GL non disponibile\n";return 77;}
    }
    try {
        // La superficie offscreen non garantisce un framebuffer predefinito
        // utilizzabile su macOS. Mantenerlo vivo fino al rilascio della cache.
        std::unique_ptr<QOpenGLFramebufferObject> framebuffer;
        if(gl) {
            framebuffer=std::make_unique<QOpenGLFramebufferObject>(64,64);
            require(framebuffer->isValid() && framebuffer->bind(),"framebuffer di prova disponibile");
            context.functions()->glViewport(0,0,64,64);
        }
        ForgeCad::DisplayCache cache;cache.beginFrame();
        BodyDisplay high=triangles(10000);high.instancedBase=std::make_shared<BodyDisplay>();
        std::weak_ptr<const BodyDisplay> old=high.instancedBase;
        cache.faces(high);cache.endFrame();high={};
        require(!old.expired(),"la cache mantiene vivo lo storage necessario al frame corrente");
        require(cache.statistics().entries==1,"una risorsa per la mesh corrente");
        BodyDisplay low=triangles(1);
        cache.beginFrame();cache.faces(low);cache.endFrame();
        require(old.expired(),"mesh precedente rilasciata alla fine del primo frame sostitutivo, senza ridisegni futuri");
        require(cache.statistics().entries==1,"la cache non somma vecchia e nuova qualita'");
        const auto storage=cache.statistics().sourceStorageBytes;
        for(int frame=0;frame<50;++frame) {
            cache.beginFrame();cache.faces(low);cache.faces(low);cache.endFrame();
            require(cache.statistics().entries==1 && cache.statistics().sourceStorageBytes==storage,
                    "mesh ancora usata condivisa e riutilizzata senza crescita a ogni passata/frame");
        }
        BodyDisplay alternate=low;alternate.normals[0]=QVector3D(0,1,0);
        cache.beginFrame();cache.faces(low);cache.faces(alternate);cache.endFrame();
        require(cache.statistics().entries==2,"risorse diverse usate nello stesso frame restano entrambe disponibili");
        cache.beginFrame();cache.faces(low);cache.endFrame();
        require(cache.statistics().entries==1,"risorsa non usata eliminata alla fine del frame");
        cache.beginFrame();cache.endFrame();
        require(cache.statistics().entries==0 && cache.statistics().sourceStorageBytes==0,
                "scena vuota non trattiene mesh o VBO dei frame precedenti");
        using namespace ForgeCad;
        if (gl) {
            // Le letture diagnostiche fra due frame non devono invalidare
            // il VBO. Solo la polilinea con due punti viene caricata.
            auto mesh = triangles(1);
            mesh.edges = {{QVector3D(0,0,0), QVector3D(1,0,0)}, {QVector3D(1,1,1)}};
            auto base = std::make_shared<BodyDisplay>();
            base->edges = mesh.edges;
            mesh.instancedBase = base;
            cache.beginFrame();
            cache.faces(mesh);
            cache.endFrame();
            const auto stats = cache.statistics();
            const auto repeated = cache.statistics();
            constexpr auto bytes = 8 * sizeof(QVector3D) + 3 * sizeof(GLuint);
            require(stats.readyBufferBytes == bytes && repeated.readyBufferBytes == bytes,
                    "byte di linee e indici senza duplicare la base");
            RenderMetrics metrics;
            metrics.setEnabled(true);
            RenderMeasurement measurement(&metrics);
            cache.beginFrame();
            cache.faces(mesh);
            cache.endFrame();
            const auto &counters = measurement.sample().counters;
            require(counters.meshHits == 1 && counters.meshMisses == 0 &&
                    !counters.staticMeshBytes && !counters.retiredBuffers,
                    "le statistiche preservano il riuso della mesh al frame successivo");
            require(repeated.sourceStorageBytes == stats.sourceStorageBytes,
                    "i bordi condivisi con la base restano condivisi");
            mesh.edges[0][1] = QVector3D(0,1,0);
            cache.beginFrame();
            cache.faces(mesh);
            cache.endFrame();
            require(counters.meshMisses == 1 && counters.staticMeshBytes == bytes,
                    "una modifica reale dei bordi invalida la mesh");
            cache.clear();
        }
        constexpr auto local = GraphicsMemoryBudget::Kind::VulkanLocal;
        constexpr quint64 MiB = 1024 * 1024;
        require(meshUploadAllowance({local, 6600*MiB, 6000*MiB})==0
                && meshUploadAllowance({local, 5400*MiB, 6000*MiB})==0
                && meshUploadAllowance({local, 5100*MiB, 6000*MiB})==300*MiB
                && meshUploadAllowance({local, 800*MiB, 1024*MiB})==0,
                "riserva VRAM e saturazione senza underflow");
        for (const int count : {65536, 65537}) {
            BodyDisplay indexed;
            auto order=std::make_shared<DisplayIndices>(count, 3);
            order->append(count-1);order->append(0);order->append(1);
            QVector<QVector3D> vertices(count), normals(count, QVector3D(0,0,1));
            vertices[count-1]={-1,-1,0};vertices[0]={1,-1,0};vertices[1]={0,1,0};
            indexed.vertices=DisplayVectors(std::move(vertices),order);
            indexed.normals=DisplayVectors(std::move(normals),order);
            const auto view=GpuFaceView::from(indexed.vertices,indexed.normals);
            require(view.indices && view.points==count && view.width==(count==65536?2:4)
                    && view.corners==3 && view.positions[count-1]==indexed.vertices.first(),
                    "canali compatti e ultimo indice a 16 e 32 bit");
            auto detached=indexed.normals;
            detached[0]=QVector3D(0,1,0);
            require(!GpuFaceView::from(indexed.vertices,detached).indices,
                    "normali separate richiedono il percorso diretto");
            if (!gl) continue;
            const QVector<QMatrix4x4> transforms{QMatrix4x4()};
            cache.beginFrame();
            cache.faces(indexed);
            cache.instancedFaces(indexed,transforms);
            for (const bool instance : {false,true}) {
                context.functions()->glClearColor(0,0,0,1);
                context.functions()->glClear(GL_COLOR_BUFFER_BIT);
                const QVector4D color(1,0,0,1);
                if(instance)cache.pickingInstancedFaces(indexed,transforms,color);
                else cache.pickingFaces(indexed,color);
                unsigned char pixel[4]{};
                context.functions()->glReadPixels(32,32,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
                require(pixel[0]==255 && pixel[1]==0 && pixel[2]==0,"picking indicizzato in centro");
            }
            cache.endFrame();
            require(cache.statistics().readyBufferBytes==count*2*sizeof(QVector3D)+3*view.width,
                    "VBO e indici contati con la larghezza effettiva");
        }
        cache.clear();
        if(gl)require(context.functions()->glGetError()==GL_NO_ERROR,"ciclo reale VBO/VAO senza errori GL");
        std::cout<<"PASS memoria cache, rilascio al frame e riuso"<<(gl?" con OpenGL":" senza GPU")<<"\n";
    }catch(const std::exception &error){std::cerr<<error.what()<<std::endl;return 1;}
    if(gl)context.doneCurrent();
    return 0;
}
