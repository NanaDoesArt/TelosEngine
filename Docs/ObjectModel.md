# Object construction and identity

## Classes, CDOs and instances

A reflected class is identified by its canonical reflected path
(`FClassInfo::GetPath()`). Its class default object (CDO) is the template owned
by that `FClassInfo`; it is not an ordinary runtime instance and has no
independent `PersistentID`.

The CDO contains the reflected default property values for the class and the
templates for its named default subobjects. The CDO is constructed when module
class registration is completed, after the module's reflected class metadata
has been registered.

## Default subobjects

A constructor declares structural objects with `CreateDefaultSubobject`:

```cpp
RCLASS()
class RCharacter : public RObject
{
    GENERATED()

public:
    RCharacter()
    {
        Mesh = CreateDefaultSubobject<RMeshComponent>("Mesh");
        Collision = CreateDefaultSubobject<RCollisionComponent>("Collision");
    }

private:
    RPROPERTY()
    RMeshComponent* Mesh = nullptr;

    RPROPERTY()
    RCollisionComponent* Collision = nullptr;
};
```

The name is unique among the immediate owner's default subobjects. It is an
owner-local identity, not a globally unique identifier and not the component's
class identity. The complete template identity is the owning CDO/class path
plus the names along the Outer hierarchy.

A derived constructor can redeclare an inherited name with a compatible subclass
to replace the base subobject:

```cpp
RDerivedCharacter()
{
    Mesh = CreateDefaultSubobject<RAdvancedMeshComponent>("Mesh");
}
```

The derived CDO contains only the replacement. During live construction, the
base constructor's declaration resolves directly to that final concrete object,
and the derived declaration resolves to the same object rather than creating a
duplicate. Replacement requires the new component class to derive from the
original component class.

A derived constructor can instead suppress an inherited declaration:

```cpp
RDerivedCharacter()
{
    DoNotCreateDefaultSubobject("Mesh");
}
```

Suppression removes the inherited template object and clears reflected references
to it. During live construction, the base constructor's declaration returns
null, and the suppression call confirms the final CDO decision. A still-more-
derived class can reintroduce the name by declaring it again. The final CDO
hierarchy is authoritative for every live instance.

When an ordinary object is constructed, its constructor declares the same
named structure. The object runtime matches each declaration against the
corresponding CDO subobject, constructs an independent live object using the
template's concrete class, copies reflected defaults, and remaps references
from template objects to their corresponding live objects.

When one class's CDO declares a subobject of another class, that subobject is
first initialized from its own class CDO. The owning CDO constructor can then
customize it. This preserves both the component class's defaults and the
owning class's defaults. Recursive default-subobject class composition is
rejected because it cannot produce a finite template hierarchy.

Each live subobject has its own runtime `UniqueID` and `PersistentID`.
Template subobjects under the CDO have neither an independent persistent
identity nor a live-object lifetime separate from their owning CDO.

## Dynamic objects and constructor restrictions

`NewObject` creates a runtime object and is prohibited while a C++ constructor
is executing. It remains available during later lifecycle callbacks such as
`PostConstruct`. Constructor-time structural declarations must use
`CreateDefaultSubobject<T>(Name)`.

This restriction prevents an arbitrary dynamic allocation from being confused
with part of the CDO template. A default subobject is always owned by the
object whose constructor declared it; an ordinary dynamic object is owned by
the explicit Outer or the active post-construction owner.

## Reflection and initialization

## Ownership and destruction

`Outer` is a lifetime-owning relationship. Destroying an object destroys its
entire owned subtree. Reparenting with `SetOuter()` transfers the object and its
subtree to the new owner. World-owned `WObject` hierarchies reject a transfer
that would move any member to a different World, including when the moved Outer
is a plain `RObject` intermediary. Destroy the old hierarchy and create/load
new instances in the destination World instead. Same-World ownership changes
remain valid.

`TSharedObjectPtr` pins its target. A destroy request for that target or any
ancestor is refused while any member of the subtree is pinned. The tree remains
registered and attached; callers release the handles and retry. `Destroy()`
returns whether destruction completed. Weak handles do not pin lifetime and
resolve to null after the object is destroyed.

Object registry and handle operations are game-thread-only, including handle
copy, resolution, assignment, and destruction. Worker threads must communicate
through IDs or game-thread-owned messages rather than operating on object
handles directly.

Graph-load rollback destroys objects created by the load as a unit. If a load
callback publishes a strong handle to a created object outside the transaction,
rollback refuses rather than invalidating that handle. Constructors and load
callbacks should avoid publishing references or performing irreversible external
side effects before the graph load commits; those effects are outside the
object registry's rollback boundary.

Reflected properties are identified by their declaring reflected type and
property name. CDO default copying uses those property descriptors; it does not
copy unreflected C++ fields. Those fields retain the values established by the
constructor.

Engine-object properties are recognized through the existing object-reference
traits. During CDO instancing, references to the CDO or its default subobjects
are remapped to the new object hierarchy. References to external class-default
templates remain references to those templates.

The runtime completes the full default-subobject tree, attaches the root to its
requested Outer, copies reflected defaults and remaps references before calling
`PostConstruct` on the live root and its default subobjects. CDO templates do
not receive runtime `PostConstruct` callbacks.

## Serialization

Reflected object properties are serialized by default in persistent object
graphs. `RPROPERTY(Transient)` excludes a property from persistent serialization;
`RPROPERTY(DuplicateTransient)` excludes it from in-memory duplication. A
property marked only `Transient` is still copied during duplication, while a
property marked only `DuplicateTransient` is still persisted. `Config` is a
separate configuration-file mechanism and does not affect object-graph
serialization.

`RObject::Serialize` walks the dynamic reflected class and every reflected base
class, serializing the properties declared at each level. Custom
`Serialize(FArchive&)` overrides can extend the payload for non-reflected data
or special encodings, but must call the parent implementation exactly once and
must not write reflected properties a second time.

Object record version 4 stores the current reflected-property payload contract; its
header also includes the persistent identity and default-subobject name. During graph loading,
a named record reuses the matching subobject already created from its owner's
CDO; it is not constructed a second time. Graph discovery includes named default
subobjects automatically because they are part of the owning object's declared
structure; ordinary Outer-owned dynamic children still need to be reached through
non-transient reflected references. The object-graph envelope is version 3.
Incompatible development graphs are rejected rather than migrated. Ordinary
objects and live default subobjects retain their own `PersistentID` for graph
reference resolution.
