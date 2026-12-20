#pragma once
#include "xrPhysics.h"

class IPhysicsShellHolder;
struct dxGeomUserData;

// kt (#1124, Anomaly/GAMMA/Monolith): the GAMMA copy crashed in DamageReceiverCollisionCallback on a character's geom
// whose ph_ref_object was a freed object (its vtable read as text). Who left a geom in the world after its owner was
// deleted is not known yet. The holders freed are remembered here (a ring of the last 32768: address, id, section,
// name, time) and forgotten when a new holder is made at the same address; a contact one of whose geoms names a
// remembered holder is skipped before its callbacks run, and told once per freed holder with its name - so the game
// goes on and the log says whose geom stayed. A debug build stops there instead (VERIFY).
XRPHYSICS_API void kt_ph_ref_born(const IPhysicsShellHolder* holder);
XRPHYSICS_API void kt_ph_ref_gone(const IPhysicsShellHolder* holder, u16 id, const shared_str& section, const shared_str& name);
// true when a geom of the pair names a holder already freed: the contact is to be skipped
XRPHYSICS_API bool kt_ph_ref_freed_pair(const dxGeomUserData* ud1, const dxGeomUserData* ud2);
