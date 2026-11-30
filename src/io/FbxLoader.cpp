#include "io/FbxLoader.h"

#include <vtkAlgorithm.h>

#ifdef RABIT_HAS_FBX

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <vector>

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/metadata.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <vtkCellArray.h>
#include <vtkCellData.h>
#include <vtkFloatArray.h>
#include <vtkIdList.h>
#include <vtkIntArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkTrivialProducer.h>
#include <vtkUnsignedCharArray.h>

namespace
{
// Finds the image a model file refers to. The path inside the file usually points somewhere on
// the author's disk, so only the file name counts. Folders searched: the model's own folder and
// any sub folder (recursively) whose name contains "tex".
class TextureFinder
{
public:
    explicit TextureFinder(const QString& modelPath)
    {
        const QFileInfo model(modelPath);
        const QDir root = model.absoluteDir();
        scan(root.absolutePath(), false);

        QDirIterator dirs(root.absolutePath(), QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (dirs.hasNext())
        {
            const QString dir = dirs.next();
            if (QFileInfo(dir).fileName().contains(QLatin1String("tex"), Qt::CaseInsensitive))
                scan(dir, true);
        }
    }

    // Returns the absolute path or an empty string. note: set when only a similar name was found.
    QString find(const QString& reference, QString& note) const
    {
        note.clear();
        QString name = reference;
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        name = QFileInfo(name).fileName().toLower();

        for (const QFileInfo& f : m_files)
            if (f.fileName().toLower() == name)
                return f.absoluteFilePath();

        // No exact match: take the file sharing the longest name prefix (min. 12 characters).
        int best = 0;
        QString bestPath;
        for (const QFileInfo& f : m_files)
        {
            const QString other = f.fileName().toLower();
            int n = 0;
            while (n < name.size() && n < other.size() && name[n] == other[n])
                ++n;
            if (n > best)
            {
                best = n;
                bestPath = f.absoluteFilePath();
            }
        }
        if (best >= 12)
        {
            note = QStringLiteral("%1  ->  %2").arg(QFileInfo(name).fileName(), QFileInfo(bestPath).fileName());
            return bestPath;
        }
        return QString();
    }

private:
    void scan(const QString& dir, bool recursive)
    {
        static const QStringList filters = {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.tif", "*.tiff", "*.tga"};
        QDirIterator it(dir, filters, QDir::Files,
                        recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (it.hasNext())
        {
            it.next();
            m_files.append(it.fileInfo());
        }
    }

    QList<QFileInfo> m_files;
};

unsigned char toSrgbByte(float linear)
{
    const float c = std::clamp(linear, 0.0f, 1.0f);
    return static_cast<unsigned char>(std::lround(std::pow(c, 1.0f / 2.2f) * 255.0f));
}

MaterialInfo readMaterial(const aiMaterial* mat)
{
    MaterialInfo mi;

    aiString name;
    if (mat->Get(AI_MATKEY_NAME, name) == AI_SUCCESS)
        mi.name = QString::fromUtf8(name.C_Str());

    aiColor3D diffuse(0.8f, 0.8f, 0.8f);
    mat->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse);
    mi.baseColor[0] = std::clamp<double>(diffuse.r, 0.0, 1.0);
    mi.baseColor[1] = std::clamp<double>(diffuse.g, 0.0, 1.0);
    mi.baseColor[2] = std::clamp<double>(diffuse.b, 0.0, 1.0);

    // Blender's FBX exporter writes: Shininess = (1 - roughness)^2 * 100, ReflectionFactor = metallic.
    float metallic = 0.0f;
    float roughness = 0.0f;
    float shininess = 0.0f;
    float reflectivity = 0.0f;
    if (mat->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS)
        mi.metallic = metallic;
    else if (mat->Get(AI_MATKEY_REFLECTIVITY, reflectivity) == AI_SUCCESS)
        mi.metallic = reflectivity;

    if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS)
        mi.roughness = roughness;
    else if (mat->Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS)
        mi.roughness = 1.0 - std::sqrt(std::clamp<double>(shininess / 100.0, 0.0, 1.0));

    float opacity = 1.0f;
    if (mat->Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS)
        mi.opacity = std::clamp<double>(opacity, 0.0, 1.0);

    aiColor3D emissive(0.0f, 0.0f, 0.0f);
    if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
    {
        mi.emissive[0] = emissive.r;
        mi.emissive[1] = emissive.g;
        mi.emissive[2] = emissive.b;
    }

    // Linked image files (as written by the exporting program, usually an absolute path on its PC).
    auto textureOf = [&](std::initializer_list<aiTextureType> types) -> QString
    {
        aiString path;
        for (aiTextureType t : types)
        {
            if (mat->GetTextureCount(t) > 0 && mat->GetTexture(t, 0, &path) == AI_SUCCESS)
            {
                const QString ref = QString::fromUtf8(path.C_Str());
                if (!ref.startsWith(QLatin1Char('*')))   // "*N" would be an embedded texture
                    return ref;
            }
        }
        return QString();
    };
    mi.texBase = textureOf({aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE});
    mi.texNormal = textureOf({aiTextureType_NORMALS, aiTextureType_NORMAL_CAMERA});
    mi.texRoughness = textureOf({aiTextureType_DIFFUSE_ROUGHNESS, aiTextureType_SHININESS});

    const QString lower = mi.name.toLower();
    mi.carPaint = lower.contains(QLatin1String("metallic")) || lower.contains(QLatin1String("paint")) ||
                  lower.contains(QLatin1String("car_color")) || lower.contains(QLatin1String("carpaint")) ||
                  // "glossy" parts (e.g. the black grille) had a clear coat in the source program that
                  // the FBX cannot carry: only the rough base layer (Shininess 9 = roughness 0.7) arrives.
                  lower.contains(QLatin1String("glossy"));

    // The FBX only carries Phong data, so a few meanings have to come from the material name.
    // Values the file does contain (colour, roughness from Shininess, textures) are kept.
    if (lower.contains(QLatin1String("chrome")) && mi.metallic < 0.5)
        mi.metallic = 1.0;   // the exporter wrote no metallic value at all for chrome

    if (lower.contains(QLatin1String("glass")))
    {
        // Named glass is see-through. Windows get a dark tint; lamp lenses (split off by height
        // after loading, see splitLampLenses) are clear.
        mi.glass = true;
        const bool lampGlass = lower.contains(QLatin1String("tail")) || lower.contains(QLatin1String("lamp")) ||
                               lower.contains(QLatin1String("light"));
        mi.glassTinted = !lampGlass;
    }

    // lamps are named after their function
    const QString base = lower.section(QLatin1String(" | "), -1);
    mi.lamp = base == QLatin1String("lights") || base == QLatin1String("tailights") ||
              base == QLatin1String("brakelights");
    return mi;
}

// One glass material is often used for both the windscreen and the headlight lenses. Lamps sit
// low on the body, windows high: every connected piece of see-through glass whose top is below
// 70 % of the model height is moved to a clear "lamp lens" copy of its material.
void splitLampLenses(vtkPolyData* poly, QVector<MaterialInfo>& materials)
{
    auto* matIds = vtkIntArray::SafeDownCast(poly->GetCellData()->GetArray("MatId"));
    if (!matIds)
        return;

    double b[6];
    poly->GetBounds(b);
    const double height = b[5] - b[4];
    if (height <= 0.0)
        return;
    const double lensTop = b[4] + 0.70 * height;
    const double step = height * 1e-4;   // meshes are split at UV seams: weld points by position

    auto isGlass = [&](int m) { return m >= 0 && m < materials.size() && materials[m].glass; };

    std::map<std::array<long long, 3>, int> nodeOf;
    std::vector<int> parent;
    auto find = [&](int x)
    {
        while (parent[x] != x)
        {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto node = [&](vtkIdType pid)
    {
        double p[3];
        poly->GetPoint(pid, p);
        const std::array<long long, 3> key = {std::llround(p[0] / step), std::llround(p[1] / step), std::llround(p[2] / step)};
        auto it = nodeOf.find(key);
        if (it != nodeOf.end())
            return it->second;
        const int n = static_cast<int>(parent.size());
        parent.push_back(n);
        nodeOf.emplace(key, n);
        return n;
    };

    vtkNew<vtkIdList> ids;
    std::vector<int> cellNode(static_cast<size_t>(poly->GetNumberOfCells()), -1);
    for (vtkIdType cid = 0; cid < poly->GetNumberOfCells(); ++cid)
    {
        if (!isGlass(matIds->GetValue(cid)))
            continue;
        poly->GetCellPoints(cid, ids);
        if (ids->GetNumberOfIds() == 0)
            continue;
        const int first = node(ids->GetId(0));
        for (vtkIdType i = 1; i < ids->GetNumberOfIds(); ++i)
        {
            const int a = find(first);
            const int c = find(node(ids->GetId(i)));
            if (a != c)
                parent[c] = a;
        }
        cellNode[cid] = first;
    }

    // highest point of each connected piece
    std::map<int, double> top;
    for (vtkIdType cid = 0; cid < poly->GetNumberOfCells(); ++cid)
    {
        if (cellNode[cid] < 0)
            continue;
        poly->GetCellPoints(cid, ids);
        double& t = top.try_emplace(find(cellNode[cid]), -1e300).first->second;
        for (vtkIdType i = 0; i < ids->GetNumberOfIds(); ++i)
            t = std::max(t, poly->GetPoint(ids->GetId(i))[2]);
    }

    std::map<int, int> lensOf;   // material -> its clear lens copy
    for (vtkIdType cid = 0; cid < poly->GetNumberOfCells(); ++cid)
    {
        if (cellNode[cid] < 0 || top[find(cellNode[cid])] >= lensTop)
            continue;
        const int m = matIds->GetValue(cid);
        auto it = lensOf.find(m);
        if (it == lensOf.end())
        {
            MaterialInfo lens = materials[m];
            lens.name += QStringLiteral(" (lamp lens)");
            lens.glassTinted = false;
            materials.push_back(lens);
            it = lensOf.emplace(m, materials.size() - 1).first;
        }
        matIds->SetValue(cid, it->second);
    }
}

class Builder
{
public:
    Builder()
    {
        m_points->SetDataTypeToFloat();
        m_normals->SetName("Normals");
        m_normals->SetNumberOfComponents(3);
        m_partIds->SetName("PartId");
        m_matColors->SetName("MatColor");
        m_matColors->SetNumberOfComponents(3);
        m_matIds->SetName("MatId");
        m_tcoords->SetName("TCoords");
        m_tcoords->SetNumberOfComponents(2);
    }

    void visit(const aiScene* scene, const aiNode* node, const aiMatrix4x4& parent)
    {
        const aiMatrix4x4 world = parent * node->mTransformation;
        const QString nodeName = QString::fromUtf8(node->mName.C_Str());

        for (unsigned i = 0; i < node->mNumMeshes; ++i)
            addMesh(scene, scene->mMeshes[node->mMeshes[i]], world, nodeName);

        for (unsigned i = 0; i < node->mNumChildren; ++i)
            visit(scene, node->mChildren[i], world);
    }

    vtkSmartPointer<vtkPolyData> finish(QStringList& partNames)
    {
        // Order: named groups first, "Object_*" groups last, each in natural order.
        std::vector<int> order(m_groupNames.size());
        std::iota(order.begin(), order.end(), 0);

        QCollator collator;
        collator.setNumericMode(true);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b)
        {
            const bool ga = m_groupNames[a].startsWith("Object_");
            const bool gb = m_groupNames[b].startsWith("Object_");
            if (ga != gb)
                return !ga;
            return collator.compare(m_groupNames[a], m_groupNames[b]) < 0;
        });

        std::vector<int> remap(order.size());
        partNames.clear();
        for (size_t newIdx = 0; newIdx < order.size(); ++newIdx)
        {
            remap[order[newIdx]] = static_cast<int>(newIdx);
            partNames << m_groupNames[order[newIdx]];
        }
        for (vtkIdType i = 0; i < m_partIds->GetNumberOfTuples(); ++i)
            m_partIds->SetValue(i, remap[m_partIds->GetValue(i)]);

        auto poly = vtkSmartPointer<vtkPolyData>::New();
        poly->SetPoints(m_points);
        poly->SetPolys(m_polys);
        poly->GetPointData()->SetNormals(m_normals);
        poly->GetCellData()->AddArray(m_partIds);
        poly->GetCellData()->AddArray(m_matColors);
        poly->GetCellData()->AddArray(m_matIds);
        poly->GetPointData()->SetTCoords(m_tcoords);
        return poly;
    }

    vtkIdType cellCount() const { return m_polys->GetNumberOfCells(); }

private:
    int groupFor(const QString& nodeName)
    {
        // "Name.001" / "Name.002" come from Blender splitting one object by material.
        static const QRegularExpression suffix(QStringLiteral("\\.\\d{3}$"));
        QString base = nodeName;
        base.remove(suffix);

        auto it = m_groupIndex.find(base);
        if (it != m_groupIndex.end())
            return it.value();

        const int idx = m_groupNames.size();
        m_groupNames << base;
        m_groupIndex.insert(base, idx);
        return idx;
    }

    void addMesh(const aiScene* scene, const aiMesh* mesh, const aiMatrix4x4& world, const QString& nodeName)
    {
        if (!(mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE) || mesh->mNumVertices == 0)
            return;

        const int group = groupFor(nodeName);

        aiColor3D diffuse(0.8f, 0.8f, 0.8f);
        if (mesh->mMaterialIndex < scene->mNumMaterials)
            scene->mMaterials[mesh->mMaterialIndex]->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse);
        const unsigned char rgb[3] = {toSrgbByte(diffuse.r), toSrgbByte(diffuse.g), toSrgbByte(diffuse.b)};

        aiMatrix3x3 normalMatrix(world);
        const float det = normalMatrix.Determinant();
        normalMatrix.Inverse().Transpose();
        const bool mirrored = det < 0.0f;

        const vtkIdType base = m_points->GetNumberOfPoints();
        for (unsigned v = 0; v < mesh->mNumVertices; ++v)
        {
            const aiVector3D p = world * mesh->mVertices[v];
            m_points->InsertNextPoint(p.x, p.y, p.z);

            aiVector3D n(0.0f, 0.0f, 1.0f);
            if (mesh->HasNormals())
            {
                n = normalMatrix * mesh->mNormals[v];
                if (n.SquareLength() > 0.0f)
                    n.Normalize();
            }
            m_normals->InsertNextTuple3(n.x, n.y, n.z);

            if (mesh->HasTextureCoords(0))
                m_tcoords->InsertNextTuple2(mesh->mTextureCoords[0][v].x, mesh->mTextureCoords[0][v].y);
            else
                m_tcoords->InsertNextTuple2(0.0, 0.0);
        }

        for (unsigned f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3)
                continue;

            vtkIdType ids[3] = {base + face.mIndices[0], base + face.mIndices[1], base + face.mIndices[2]};
            if (mirrored)
                std::swap(ids[1], ids[2]);   // a mirrored transform flips the winding order

            m_polys->InsertNextCell(3, ids);
            m_partIds->InsertNextValue(group);
            m_matColors->InsertNextTuple3(rgb[0], rgb[1], rgb[2]);
            m_matIds->InsertNextValue(static_cast<int>(mesh->mMaterialIndex));
        }
    }

    vtkNew<vtkPoints> m_points;
    vtkNew<vtkFloatArray> m_normals;
    vtkNew<vtkCellArray> m_polys;
    vtkNew<vtkIntArray> m_partIds;
    vtkNew<vtkUnsignedCharArray> m_matColors;
    vtkNew<vtkIntArray> m_matIds;
    vtkNew<vtkFloatArray> m_tcoords;

    QStringList m_groupNames;
    QHash<QString, int> m_groupIndex;
};
}

namespace FbxLoader
{
bool isAvailable()
{
    return true;
}

vtkSmartPointer<vtkAlgorithm> load(const QString& filePath, QStringList& partNames, QVector<MaterialInfo>& materials, QString& errorMessage, QStringList* notes)
{
    errorMessage.clear();
    partNames.clear();
    materials.clear();

    // Read through Qt so non-ASCII paths work (Assimp's own file API uses the ANSI code page).
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
    {
        errorMessage = QStringLiteral("Cannot open file: %1").arg(filePath);
        return nullptr;
    }
    const QByteArray bytes = file.readAll();

    Assimp::Importer importer;
    // Keep one node per FBX model (no extra "$AssimpFbx$" pivot nodes).
    importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);

    const aiScene* scene = importer.ReadFileFromMemory(
        bytes.constData(), static_cast<size_t>(bytes.size()),
        aiProcess_Triangulate | aiProcess_GenSmoothNormals | aiProcess_SortByPType,
        "fbx");

    if (!scene || !scene->mRootNode)
    {
        errorMessage = QStringLiteral("Failed to read FBX: %1").arg(QString::fromUtf8(importer.GetErrorString()));
        return nullptr;
    }

    // Assimp converts every FBX scene to a Y-up system (it puts that conversion in
    // the root node, whatever the file's own UpAxis says). The viewer uses +Z as
    // "up", so rotate +90 deg about X: (x,y,z) -> (x,-z,y).
    aiMatrix4x4 axisFix;
    aiMatrix4x4::RotationX(1.57079632679f, axisFix);

    Builder builder;
    builder.visit(scene, scene->mRootNode, axisFix);

    if (builder.cellCount() == 0)
    {
        errorMessage = QStringLiteral("The FBX file contains no triangle meshes.");
        return nullptr;
    }

    // Material table (PBR values recovered from the Phong data the exporter wrote).
    for (unsigned i = 0; i < scene->mNumMaterials; ++i)
        materials.push_back(readMaterial(scene->mMaterials[i]));

    // Point the texture references at real files.
    {
        const TextureFinder finder(filePath);
        int linked = 0;
        int missing = 0;
        for (MaterialInfo& m : materials)
        {
            for (QString* ref : {&m.texBase, &m.texNormal, &m.texRoughness})
            {
                if (ref->isEmpty())
                    continue;
                QString note;
                const QString found = finder.find(*ref, note);
                if (found.isEmpty())
                {
                    ++missing;
                    if (notes)
                        notes->append(QStringLiteral("텍스처 파일을 찾지 못함: %1").arg(QFileInfo(*ref).fileName()));
                }
                else
                {
                    ++linked;
                    if (notes && !note.isEmpty() && !notes->contains(note))
                        notes->append(QStringLiteral("비슷한 이름의 파일로 연결: ") + note);
                }
                *ref = found;
            }
        }
        if (notes && (linked > 0 || missing > 0))
            notes->prepend(QStringLiteral("텍스처 %1개 연결, %2개 못 찾음").arg(linked).arg(missing));
    }

    auto poly = builder.finish(partNames);
    splitLampLenses(poly, materials);

    vtkNew<vtkTrivialProducer> producer;
    producer->SetOutput(poly);
    return producer;
}
}

#else  // !RABIT_HAS_FBX

namespace FbxLoader
{
bool isAvailable()
{
    return false;
}

vtkSmartPointer<vtkAlgorithm> load(const QString&, QStringList&, QVector<MaterialInfo>&, QString& errorMessage, QStringList*)
{
    errorMessage = QStringLiteral("This build has no FBX support (Assimp was not found when configuring).");
    return nullptr;
}
}

#endif
