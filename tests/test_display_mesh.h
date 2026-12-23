// Incluso nella classe amica del viewport. Geometria esatta separata dalla
// precisione float della scena; nessun documento originale e nessun contesto GL.
static void displayMeshTests() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    const auto check = [](const Body &body, const BodyDisplay &mesh) {
        require(mesh.vertices.size() % 3 == 0 && mesh.normals.size() == mesh.vertices.size()
                && mesh.triangleFaces.size() * 3 == mesh.vertices.size(), "array display e mappa facce coerenti");
        const auto faces=body.faces();
        for (qsizetype i=0; i<mesh.vertices.size(); i+=3) {
            const auto &a=mesh.vertices[i], &b=mesh.vertices[i+1], &c=mesh.vertices[i+2];
            long double u[3],v[3];
            for(int j=0;j<3;++j) {
                require(std::isfinite(a[j]) && std::isfinite(b[j]) && std::isfinite(c[j]), "vertici display finiti");
                u[j]=static_cast<long double>(b[j])-a[j];v[j]=static_cast<long double>(c[j])-a[j];
            }
            require(u[1]*v[2]!=u[2]*v[1] || u[2]*v[0]!=u[0]*v[2] || u[0]*v[1]!=u[1]*v[0],
                    "nessun triangolo display collassato dopo conversione float");
            require(std::find(faces.begin(),faces.end(),FaceId(mesh.triangleFaces[i/3]))!=faces.end(),
                    "ID del triangolo appartiene ancora al B-rep");
        }
        require(mesh.faceIds.size()==mesh.faceLabelPoints.size(), "etichette e ID facce allineati");
        for(int face:mesh.faceIds) require(mesh.triangleFaces.contains(face), "etichetta soltanto su faccia con triangoli visibili");
        require(mesh.edgeIds.size()==mesh.edges.size(), "ID dei bordi conservati");
    };
    // Soglia esatta dei 16 bit, identità della cache e separazione in scrittura.
    require(!DisplayIndices::worthwhile(8,36) && !DisplayIndices::worthwhile(998,999),
            "mesh piccole o senza riuso restano dirette");
    for (int count : {65536,65537}) {
        DisplayIndices order(count,3);
        order.append(count-1);order.append(0);order.append(count-1);
        require(order.at(0)==count-1 && order.at(1)==0 && order.bytes()==3*(count==65536?2:4),
                "ultimo indice a 16 bit e primo indice a 32 bit");
    }
    // Il blocco resta disponibile dopo la distruzione del produttore e
    // delle copie non più usate. I canali si separano solo alla scrittura.
    {
        constexpr qsizetype count=65537;
        require(!DisplayIndices::usePages(1, count, 3 * count)
                && DisplayIndices::usePages(2, count, 3 * count)
                && !DisplayIndices::usePages(1, 200000, 897151)
                && DisplayIndices::usePages(1, 200000, 897152),
                "decisione per qualità e dimensione complessiva a 8 MiB");
        MeshBuffer<quint16> ordinary;
        ordinary.prepare(65536, false);
        require(!ordinary.mapped(), "blocco da 128 KiB su heap per corpo ordinario");
        MeshBuffer<quint16> small, boundary;
        small.prepare(32767);boundary.prepare(131072);
        require(!small.mapped(),"sotto 64 KiB resta il vettore Qt");
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
        require(boundary.mapped(),"256 KiB usa sempre pagine dedicate se ammesse");
#endif
        boundary.append(7);
        boundary.squeeze();
        require(!boundary.mapped() && boundary.size()==1 && boundary.at(0)==7,
                "dopo il filtro un blocco piccolo torna diretto");
        DisplayVectors saved;
        {
            MeshBuffer<QVector3D> points;
            points.prepare(count);
            DisplayIndices order(count,count);
            for (qsizetype k=0;k<count;++k) {
                points.append(QVector3D(float(k),1,2));
                order.append(count-1-k);
            }
            saved=DisplayVectors(std::move(points),std::make_shared<const DisplayIndices>(std::move(order)));
        }
        const auto snapshot=saved;
        require(snapshot.first().x()==65536 && snapshot.at(count-1).x()==0
                && snapshot.storageKey()==saved.storageKey(),"snapshot dei blocchi grandi");
        saved[0]=QVector3D(1,2,3);
        require(!saved.indices() && snapshot.first().x()==65536 && saved.first().x()==1,
                "scrittura privata dopo il rilascio del produttore");
        saved.clear();
        require(saved.isEmpty() && snapshot.at(2).x()==65534,"rilascio indipendente dei canali");
    }
    const auto sphere=makeSphere(Frame3(),10);
    BodyDisplay indexed;
    forgeTessellate(sphere,2,indexed);
    check(sphere,indexed);
    const auto &v=indexed.vertices;
    const auto &n=indexed.normals;
    require(v.indices() && v.indices()==n.indices() && indexed.vertexStorageBytes()<v.size()*qsizetype(2*sizeof(QVector3D)),
            "posizioni e normali condividono un solo ordine compatto");
    const auto points=v.expanded(), normals=n.expanded();
    qsizetype i=0;
    for(const auto &point:v) {
        require(point==points.at(i) && n.at(i)==normals.at(i), "lettura indicizzata e iterazione in ordine");
        ++i;
    }
    require(i==v.size(),"iterazione completa");
    QByteArray compact, direct;
    QDataStream out(&compact,QIODevice::WriteOnly), reference(&direct,QIODevice::WriteOnly);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    reference.setFloatingPointPrecision(QDataStream::SinglePrecision);
    out<<v<<n; reference<<points<<normals;
    require(compact==direct,"formato della cache indipendente dagli indici");
    auto copy=indexed;
    const auto originalPoint=v.first();
    copy.vertices[0]=originalPoint+QVector3D(1,0,0);
    require(!copy.vertices.indices() && copy.vertices.storageKey()!=v.storageKey() && v.first()==originalPoint
            && copy.normals.indices()==n.indices() && copy.normals.storageKey()==n.storageKey(),
            "scrittura locale separa solo il canale modificato e preserva lo snapshot");
    for(int quality:{0,1,2}) {
        // La larghezza resta esatta in double, ma a x=1e8 i due lati
        // coincidono in float: quattro facce collassano, due rimangono.
        const Body partial=makeBox(Frame3(Vec3(1e8,0,0),Vec3(0,0,1),Vec3(1,0,0)),1,4,4);
        const auto original=writeBodyBinary(partial);
        BodyDisplay mesh;forgeTessellate(partial,quality,mesh);check(partial,mesh);
        require(mesh.triangleFaces.size()==4 && mesh.faceIds.size()==2 && mesh.edges.size()==12,
                "rimosse solo le facce collassate, conservati i bordi esatti");
        BodyDisplay patch,retained;
        forgeExtrusionPreviewDisplay({},partial,quality,patch,3,&retained);check(partial,patch);
        require(patch.vertices==mesh.vertices && patch.normals==mesh.normals && patch.triangleFaces==mesh.triangleFaces
                && retained.vertices.isEmpty(), "anteprima fresca applica lo stesso filtro della scena");
        require(writeBodyBinary(partial)==original, "filtro della scena e anteprima non modifica la geometria esatta");

        const Body collapsed=makeBox(Frame3(Vec3(1e8,1e8,1e8),Vec3(0,0,1),Vec3(1,0,0)),1,1,1);
        forgeTessellate(collapsed,quality,mesh);check(collapsed,mesh);
        require(mesh.vertices.isEmpty() && mesh.faceIds.isEmpty() && !mesh.edges.isEmpty(),
                "facce completamente collassate senza triangoli o etichette spurie");
        const Body thin=makeBox(Frame3(),1e-5,4,4);
        forgeTessellate(thin,quality,mesh);check(thin,mesh);
        TessellationOptions options;
        options.deflection=std::sqrt(32.0+1e-10)*(quality==0 ? 4e-3 : quality==1 ? 1e-3 : 2e-4);
        options.angle=quality==0 ? 0.5 : quality==1 ? 0.25 : 0.1;
        const auto exactMesh=tessellate(thin,options);
        std::size_t exactTriangles=0;
        for(const auto &face:exactMesh.faces) exactTriangles+=face.triangles.size();
        require(exactTriangles>=12 && mesh.triangleFaces.size()==qsizetype(exactTriangles) && mesh.faceIds.size()==6,
                "tutti i triangoli sottili rappresentabili della tassellazione double sono conservati");
    }
    const Body base=makeBox(Frame3(),2,4,4), result=makeBox(Frame3(),3,4,4);
    BodyDisplay full,fresh,retained;
    forgeTessellate(result,1,full);
    forgeExtrusionPreviewDisplay({std::make_shared<const Body>(base)},result,1,fresh,3,&retained);
    check(result,fresh);check(result,retained);
    require(!fresh.vertices.isEmpty() && !retained.vertices.isEmpty()
            && fresh.vertices.size()+retained.vertices.size()==full.vertices.size(),
            "patch e facce conservate suddividono la superficie senza perdere triangoli");
    // Ogni triangolo valido della scena conserva la faccia selezionabile
    // anche dopo la compattazione dei buffer.
    for(qsizetype i=0;i<full.vertices.size();i+=3) {
        const QVector3D center=(full.vertices[i]+full.vertices[i+1]+full.vertices[i+2])/3;
        const QVector3D normal=full.normals[i];FaceHit hit;
        require(forgePickFace(result,center+normal*10,-normal,hit,full.rayIndex.get())
                && hit.face==full.triangleFaces[i/3], "picking esatto concorde con ID del triangolo visibile");
    }
    BodyDisplay old=full;
    const int patchFace=fresh.triangleFaces.first();
    const auto append=[&](const QVector3D &a,const QVector3D &b,const QVector3D &c) {
        old.vertices.append(a);old.vertices.append(b);old.vertices.append(c);
        for(int i=0;i<3;++i)old.normals.append(QVector3D(1,0,0));
        old.triangleFaces.append(patchFace);
    };
    append({3,0,0},{3,1,1},{3,2,2}); // collineari, tutti distinti
    append({3,0,0},{3,1.1234567f,2.7654321f},{3,1.1234567f,2.7654321f}); // cross(v,v), anche con FMA
    append({3,0,0},{3,1,0},{3,0,std::numeric_limits<float>::infinity()});
    append({3,0,0},{3,1e-25f,0},{3,0,1e-25f}); // valido, area non rappresentabile in float
    const auto snapshot=old.vertices;
    BodyDisplay reused;forgeBlendPreviewDisplay(base,result,1,reused,3,&old);check(result,reused);
    require(reused.vertices.size()==fresh.vertices.size()+3 && reused.triangleFaces.size()==fresh.triangleFaces.size()+1,
            "riuso cache precedente filtra degeneri e non finiti ma conserva triangolo piccolissimo");
    require(reused.vertices.mid(0,fresh.vertices.size())==fresh.vertices && reused.normals.mid(0,fresh.normals.size())==fresh.normals,
            "riuso preserva ordine e normali dei triangoli validi");
    BodyDisplay cut,rest;
    const auto source=std::make_shared<const Body>(base);
    forgeExtrusionPreviewDisplay({source},result,1,cut,3,&rest,&old);
    require(cut.vertices==reused.vertices && rest.vertices==retained.vertices,
            "taglio separa la mesh preesistente inclusi i triangoli validi della cache");
    BodyDisplay recovered;
    forgeExtrusionPreviewDisplay({source},result,1,cut,3,&recovered,&fresh);
    require(recovered.vertices==retained.vertices && cut.vertices==fresh.vertices,
            "cache parziale rigenera anche le facce conservate");
    require(old.vertices.storageKey()==snapshot.storageKey() && old.vertices.size()==full.vertices.size()+12,
            "filtro anteprima non modifica cache sorgente o snapshot");
    std::cout << "PASS display float, anteprime, cache precedenti e picking\n";
}
