#include "../SerializerInterface.h"
#include "../Utilities.h"
#include <osgDB/ReadFile>
#include <osg/Texture2D>
using namespace osgVerse;

class ImageSerializerInterface : public ObjectSerializerInterface
{
public:
    ImageSerializerInterface(osg::Object* obj, LibraryEntry* entry, const LibraryEntry::Property& prop)
        : ObjectSerializerInterface(obj, entry, prop)
    {
        std::string imgName = getImageName();
        _imagePreview = new ImageButton(imgName);
        _imagePreview->callback = [this](ImGuiManager* mgr, ImGuiContentHandler* content,
                                         ImGuiComponentBase* me)
        { openViewer(mgr, content); };
    }

    virtual ItemType getType() const { return ObjectType; };

    virtual bool showProperty(ImGuiManager* mgr, ImGuiContentHandler* content)
    {
        if (isDirty())
        {
            osg::Object* newValue = NULL;
            _entry->getProperty(_object.get(), _property.name, newValue);
            _valueImage = dynamic_cast<osg::Image*>(newValue);
            _valueObject = newValue; _lastManager = mgr;

            int w = _valueImage.valid() ? _valueImage->s() : 0;
            int h = _valueImage.valid() ? _valueImage->t() : 0;
            std::string imgName = getImageName();
            mgr->setGuiTexture(imgName, new osg::Texture2D(_valueImage.get()));
            if (w > 0 && h > 0) _imagePreview->size.set((w < 128) ? w : (w * 128 / h), (h < 128) ? h : 128);

            if (_viewer.valid() && _valueImage.valid())
            {
                _viewer->imageName = imgName;
                _viewer->imageSize.set((float)w, (float)h);
            }

            SerializerFactory* factory = SerializerFactory::instance();
            if (_valueObject.valid())
                _valueEntry = factory->createInterfaces(_valueObject.get(), _entry.get(), _serializerUIs);
            for (size_t i = 0; i < _serializerUIs.size(); ++i)
                _serializerUIs[i]->addIndent(2.0f);
        }

        bool done = _imagePreview->show(mgr, content);
        for (size_t i = 0; i < _serializerUIs.size(); ++i)
            done |= _serializerUIs[i]->show(mgr, content);
        return done;
    }

protected:
    std::string getImageName() const
    { return TR(_property.name) + _postfix + "_IMG"; }

    void openViewer(ImGuiManager* mgr, ImGuiContentHandler* content)
    {
        if (!_valueImage.valid()) return;
        if (!_viewer)
        {
            _viewer = new ImageViewerWindow(
                TR(_property.name) + " Viewer###imageviewer" + _postfix.substr(2));
            osg::observer_ptr<ImageSerializerInterface> self(this);
            _viewer->replaceCallback = [self](ImGuiManager* m, ImGuiContentHandler*,
                                              ImGuiComponentBase*)
            { if (self.valid()) self->replaceImage(m); };
        }

        _viewer->imageName = getImageName();
        _viewer->imageSize.set((float)_valueImage->s(), (float)_valueImage->t());
        _viewer->fitToWindow = true; _viewer->isOpen = true; _viewer->sizeApplied = false;
        ImGuiComponentBase::registerFloatingWindow(_viewer.get());
    }

    void replaceImage(ImGuiManager* mgr)
    {
        if (!_object.valid() || !_entry.valid()) return;
        std::string file = FileDialog::selectFile(
            TR("Replace Image"), ".",
            "*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.dds;*.ktx;*.ktx2;*.tif;*.tiff;*.hdr;*.exr|Image files");
        if (file.empty()) return;

        osg::ref_ptr<osg::Image> image = osgDB::readImageFile(file);
        if (!image.valid())
        {
            FileDialog::notify(FileDialog::Error, TR("Replace Image"),
                               TR("Failed to load image file:") + "\n" + file, FileDialog::Ok);
            return;
        }

        if (!_entry->setProperty(_object.get(), _property.name, (osg::Object*)image.get()))
        {
            FileDialog::notify(FileDialog::Error, TR("Replace Image"),
                               TR("Failed to replace the image property."), FileDialog::Ok);
            return;
        }

        _valueImage = image.get(); _valueObject = image.get();
        if (mgr) mgr->setGuiTexture(getImageName(), new osg::Texture2D(image.get()));
        if (_viewer.valid())
        {
            _viewer->imageName = getImageName();
            _viewer->imageSize.set((float)image->s(), (float)image->t());
            _viewer->fitToWindow = true;
        }
        dirty(); doneEditing();
    }

    virtual ~ImageSerializerInterface()
    {
        if (_lastManager.valid()) _lastManager->removeGuiTexture(getImageName());
        if (_viewer.valid()) _viewer->isOpen = false;
    }

    osg::observer_ptr<osg::Image> _valueImage;
    osg::observer_ptr<ImGuiManager> _lastManager;
    osg::ref_ptr<ImageButton> _imagePreview;
    osg::ref_ptr<ImageViewerWindow> _viewer;
};

REGISTER_SERIALIZER_INTERFACE(IMAGE, ImageSerializerInterface)
