#pragma once
#include "Containers/String.h"
#include "Templates/TypeName.h"

class RObject;

// ==============================================================================
// Reflected interfaces
//
// An interface is a plain class: it does not derive from RObject and has no data. Its
// public base interfaces are discovered from C++ inheritance:
//
//     RINTERFACE() class ISensor
//     {
//         GENERATED()
//         virtual float Read() const = 0;
//     };
//
// An RObject class implements an interface by inheriting it publicly:
//
//     RCLASS() class WSensor : public RObject, public ISensor
//     {
//         GENERATED()
//     public:
//         float Read() const override { return 1.0f; }
//     };
//
// HeaderTool derives InterfaceBases and InterfaceTypes from the AST. You do not repeat
// the interface list in another macro: the C++ base declaration is the only source of
// truth. The generated thunk performs the multiple-inheritance pointer adjustment in
// the module that owns the concrete class.
//
// An interface may extend other interfaces in exactly the same way:
//
//     RINTERFACE() class ITunedRadio : public IRadio
//     {
//         GENERATED()
//         virtual float GetFrequency() const = 0;
//     };
//
// Implementing ITunedRadio also makes its base interfaces queryable, because extending
// an interface is a promise to implement its bases too.
//
// Interfaces may live in namespaces, and the name the registry uses is the compiler's
// qualified name (Gameplay::IInteractable, Editor::IInteractable). You never type it.
// Two interfaces with the same simple name are different types, as they should be.
// ==============================================================================

// One interface implemented by a class.
//
// Name is an owned FString, not a pointer to the interface's string literal: the module
// that declared the interface can be unloaded while a class in another module is still
// registered (nothing records that dependency), and a pointer into a freed DLL is the
// one kind of dangling pointer that can be neither checked nor recovered from.
struct FImplementedInterface
{
    FString Name;

    // Object -> interface subobject. The module that defines the class owns this function,
    // so the class must be unregistered before that module's library is freed.
    void* (*GetAddress)(RObject* Object) = nullptr;
};

// A compile-time list of interface types. CTAD is not used anywhere; the empty list is a
// valid instantiation, which is what makes a base-free RINTERFACE() work.
template <typename... TInterfaces>
struct TInterfaceList
{
};

// The prefix RINTERFACE() is discovered by HeaderTool. GENERATED() supplies the interface
// name and its InterfaceBases alias without adding a base class or changing virtual layout.
#define RINTERFACE()

// Compatibility for local interfaces not processed by the module HeaderTool.
#define RINTERFACE_LEGACY(InterfaceName, ...) \
public: \
    using InterfaceBases = TInterfaceList<__VA_ARGS__>; \
    static const char* StaticInterfaceName() { return QualifiedTypeName<InterfaceName>(); } \

// Legacy compatibility for translation-unit-local classes that are not processed by
// HeaderTool. Public reflected classes derive InterfaceTypes from their actual base list;
// do not use RIMPLEMENTS() in a HeaderTool-managed class.
#define RIMPLEMENTS(...) \
public: \
    using InterfaceTypes = TInterfaceList<__VA_ARGS__>; \
private:
