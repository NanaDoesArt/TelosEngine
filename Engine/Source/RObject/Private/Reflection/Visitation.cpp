#include "Reflection/Visitation.h"
#include "Logging/Log.h"

namespace ReflectionVisitation
{
    RObject_API int32_t VisitEngineReferences(const FTypeInfo& Type, void* Value, FEngineReferenceVisitor Visitor)
    {
        int32_t Visited = 0;
        if (!Value)
        {
            return 0;
        }

        for (const FPropertyInfo& Property : Type.Properties)
        {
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

            if (MemberType.Kind == ETypeKind::Class)
            {
                // The member value is an engine object reference: hand it to the visitor and
                // count one visit. The visitor decides what the reference means.
                if (Visitor)
                {
                    RObject* Object = *static_cast<RObject**>(Address);
                    Visitor(Object, Property, MemberType);
                }
                ++Visited;
                continue;
            }

            if (MemberType.Kind == ETypeKind::Struct)
            {
                // Nested value types compose: descend into the member value with its own
                // metadata, so nested structures are walked depth-first without the caller
                // having to know the shape by hand.
                Visited += VisitEngineReferences(MemberType, Address, Visitor);
            }
        }

        return Visited;
    }
}