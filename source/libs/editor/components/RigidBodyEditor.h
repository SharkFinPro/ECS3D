#ifndef RIGIDBODYEDITOR_H
#define RIGIDBODYEDITOR_H

class AssetRegistry;
class ComponentEditor;

// With a registry, the Friction row notes when the object's collider has a physics material that replaces it.
void registerRigidBodyEditor(ComponentEditor& componentEditor, const AssetRegistry* assetRegistry = nullptr);



#endif //RIGIDBODYEDITOR_H
