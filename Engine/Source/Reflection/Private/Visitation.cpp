#include "Reflection/Visitation.h"
#include "Logging/Log.h"

namespace ReflectionVisitation
{
    Reflection_API int32_t VisitEngineReferences(const FTypeInfo& Type, void* Value, FEngineReferenceVisitor Visitor)
    {
        int32_t Visited = 0;
        if (!Value)
        {
            return 0;
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
            if (Property.Reference == EPropertyReference::EngineObject)
            {
                // The property carries the accessor that reads the member through its real
                // type; nothing here assumes the pointer sits at the start of the storage.
                // A descriptor that reached the registry always has both, but a locally built
                // one may not, so treat a missing accessor as a property that is not a
                // reference rather than calling through null.
                if (!Property.ResolveReference)
                {
                    continue;
                }

                RObject* Object = static_cast<RObject*>(Property.ResolveReference(Value));
                if (Visitor)
                {
                    Visitor(Object, Property);
                }
                ++Visited;
                continue;
            }

            if (!Property.Type)
            {
                // The member type is not registered (or is an array, which is not supported
                // yet); there is nothing to visit through it.
                continue;
            }

            const FTypeInfo& MemberType = *Property.Type;

            void* Address = nullptr;
            if (Property.GetMutable)
            {
                Address = Property.GetMutable(Value);
            }
            else
            {
                const void* ConstAddress = Property.GetConst(Value);
                Address = const_cast<void*>(ConstAddress);
            }

            if (MemberType.Kind == ETypeKind::Struct || MemberType.Kind == ETypeKind::Class)
            {
                // Value members compose: descend into the member value with its own metadata,
                // so nested structures are walked depth-first without the caller having to
                // know the shape by hand.
                Visited += VisitEngineReferences(MemberType, Address, Visitor);
            }
        }

        return Visited;
    }
}