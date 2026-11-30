#include "render/TextureLoader.h"

#include <algorithm>

#include <vtkImageData.h>
#include <vtkImageReader2.h>
#include <vtkImageReader2Factory.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkTexture.h>
#include <vtkUnsignedCharArray.h>

namespace
{
vtkSmartPointer<vtkImageData> readImage(const QString& path)
{
    const QByteArray utf8 = path.toUtf8();

    vtkSmartPointer<vtkImageReader2> reader;
    reader.TakeReference(vtkImageReader2Factory::CreateImageReader2(utf8.constData()));
    if (!reader)
        return nullptr;

    reader->SetFileName(utf8.constData());
    reader->Update();

    vtkImageData* out = reader->GetOutput();
    int dims[3];
    out->GetDimensions(dims);
    if (dims[0] < 1 || dims[1] < 1)
        return nullptr;

    auto copy = vtkSmartPointer<vtkImageData>::New();
    copy->ShallowCopy(out);
    return copy;
}

void configure(vtkTexture* tex, bool srgb)
{
    tex->RepeatOn();
    tex->InterpolateOn();
    tex->MipmapOn();
    tex->SetUseSRGBColorSpace(srgb);
}
}

namespace TextureLoader
{
vtkSmartPointer<vtkTexture> load(const QString& path, bool srgb)
{
    auto image = readImage(path);
    if (!image)
        return nullptr;

    auto tex = vtkSmartPointer<vtkTexture>::New();
    tex->SetInputData(image);
    configure(tex, srgb);
    return tex;
}

vtkSmartPointer<vtkTexture> makeOrm(const QString& roughnessPath, double metallic)
{
    auto image = readImage(roughnessPath);
    if (!image)
        return nullptr;

    vtkDataArray* src = image->GetPointData()->GetScalars();
    if (!src)
        return nullptr;

    int dims[3];
    image->GetDimensions(dims);
    const vtkIdType n = static_cast<vtkIdType>(dims[0]) * dims[1];

    // Roughness is the first channel; 16-bit images are reduced to 8 bit.
    const double maxValue = src->GetDataTypeMax();
    const double scale = (src->GetDataType() == VTK_UNSIGNED_CHAR || src->GetDataType() == VTK_UNSIGNED_SHORT)
                             ? 255.0 / maxValue
                             : 255.0;

    vtkNew<vtkUnsignedCharArray> orm;
    orm->SetNumberOfComponents(3);
    orm->SetNumberOfTuples(n);
    const unsigned char b = static_cast<unsigned char>(std::min(1.0, std::max(0.0, metallic)) * 255.0 + 0.5);
    for (vtkIdType i = 0; i < n; ++i)
    {
        const double r = src->GetComponent(i, 0) * scale;
        orm->SetTuple3(i, 255.0, std::min(255.0, std::max(0.0, r)), b);
    }

    vtkNew<vtkImageData> out;
    out->SetDimensions(dims[0], dims[1], 1);
    out->GetPointData()->SetScalars(orm);

    auto tex = vtkSmartPointer<vtkTexture>::New();
    tex->SetInputData(out);
    configure(tex, false);
    return tex;
}
}
