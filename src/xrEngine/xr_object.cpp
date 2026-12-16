#include "stdafx.h"
#include "igame_level.h"

#include "xr_object.h"
#include "../xrCore/kt_env.h" // kt [perf] #880: -kt_debug
#include "xr_object_list.h" // kt [perf] #880: the destroy queue's cap
#include "../xrcdb/xr_area.h"
#include "render.h"
#include "xrLevel.h"
//#include "fbasicvisual.h"
#include "../Include/xrRender/RenderVisual.h"
#include "../Include/xrRender/Kinematics.h"

#include "x_ray.h"
#include "GameFont.h"

#include "mp_logging.h"
#include "xr_collide_form.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <intrin.h>
#pragma warning(pop)

#pragma intrinsic(_InterlockedCompareExchange)

inline void CObjectList::o_crow(CObject* O)
{
	Objects& crows = get_crows();
	VERIFY(std::find(crows.begin(), crows.end(), O) == crows.end());
	crows.push_back(O);

	O->dwFrame_AsCrow = Device.dwFrame;
}

void CObject::MakeMeCrow()
{
	if (Props.crow)
		return;

	if (!processing_enabled())
		return;

	u32 const device_frame_id = Device.dwFrame;
	u32 const object_frame_id = dwFrame_AsCrow;
	if (
		(u32)_InterlockedCompareExchange(
			(long*)&dwFrame_AsCrow,
			device_frame_id,
			object_frame_id
		) == device_frame_id
	)
		return;

	VERIFY(dwFrame_AsCrow == device_frame_id);

	Props.crow = 1;
	g_pGameLevel->Objects.o_crow(this);
}

void CObject::cName_set(shared_str N)
{
	NameObject = N;
}

void CObject::cNameSect_set(shared_str N)
{
	NameSection = N;
}

//#include "SkeletonCustom.h"
void CObject::cNameVisual_set(shared_str N)
{
	// check if equal
	if (*N && *NameVisual)
		if (N == NameVisual) return;

	// replace model
	if (*N && N[0])
	{
		IRenderVisual* old_v = renderable.visual;

		NameVisual = N;
		renderable.visual = Render->model_Create(*N);

		IKinematics* old_k = old_v ? old_v->dcast_PKinematics() : NULL;
		IKinematics* new_k = renderable.visual->dcast_PKinematics();

		/*
		if(old_k && new_k){
		new_k->Update_Callback = old_k->Update_Callback;
		new_k->Update_Callback_Param = old_k->Update_Callback_Param;
		}
		*/

#ifdef OPTIMIZE_CALCULATE_BONES
		if (new_k)
			new_k->spatialParent = SpatialComponent;

		if (old_k)
			old_k->spatialParent = nullptr;
#endif

		if (old_k && new_k)
		{
			new_k->SetUpdateCallback(old_k->GetUpdateCallback());
			new_k->SetUpdateCallbackParam(old_k->GetUpdateCallbackParam());
		}

        OnChangeVisual();
		::Render->model_Delete(old_v);
	}
	else
	{

#ifdef OPTIMIZE_CALCULATE_BONES
		if (renderable.visual)
		{
			IKinematics* new_k = renderable.visual->dcast_PKinematics();
			if (new_k)
				new_k->spatialParent = nullptr;
		}
#endif

        // The children classes will see that renderable.visual is gone, but actual deletion will happen after the callback to prevent nasty stuff
        IRenderVisual* old_v = renderable.visual;
        renderable.visual = nullptr;
        NameVisual = 0;
        OnChangeVisual();
		::Render->model_Delete(old_v);
	}
}

// flagging
void CObject::processing_activate()
{
	VERIFY3(255 != Props.bActiveCounter, "Invalid sequence of processing enable/disable calls: overflow", *cName());
	Props.bActiveCounter++;
	if (0 == (Props.bActiveCounter - 1)) g_pGameLevel->Objects.o_activate(this);
}

void CObject::processing_deactivate()
{
	VERIFY3(0 != Props.bActiveCounter, "Invalid sequence of processing enable/disable calls: underflow", *cName());
	Props.bActiveCounter--;
	if (0 == Props.bActiveCounter) g_pGameLevel->Objects.o_sleep(this);
}

void CObject::setEnabled(BOOL _enabled)
{
	if (Props.bDestroy || !SpatialComponent.get()) return;
	if (_enabled)
	{
		Props.bEnabled = 1;
		if (collidable.model)
			SpatialComponent->spatial.type |= STYPE_COLLIDEABLE;
	}
	else
	{
		Props.bEnabled = 0;
		SpatialComponent->spatial.type &= ~STYPE_COLLIDEABLE;
	}
}

void CObject::setVisible(BOOL _visible)
{
	if (Props.bDestroy) return;
	if (_visible)
	{ // Parent should control object visibility itself (??????)
		Props.bVisible = 1;
		if (renderable.visual)
			SpatialComponent->spatial.type |= STYPE_RENDERABLE;
	}
	else
	{
		Props.bVisible = 0;
		SpatialComponent->spatial.type &= ~STYPE_RENDERABLE;
	}
}

//void CObject::Center (Fvector& C) const { VERIFY2(renderable.visual,*cName()); renderable.xform.transform_tiny(C,renderable.visual->vis.sphere.P); }
void CObject::Center(Fvector& C) const
{
	VERIFY2(renderable.visual, *cName());
	if (renderable.visual)
		renderable.xform.transform_tiny(C, renderable.visual->getVisData().sphere.P);
}

//float CObject::Radius () const { VERIFY2(renderable.visual,*cName()); return renderable.visual->vis.sphere.R; }
float CObject::Radius() const
{
	VERIFY2(renderable.visual, *cName());
	return renderable.visual ? renderable.visual->getVisData().sphere.R : 0.0f;
}

//const Fbox& CObject::BoundingBox () const { VERIFY2(renderable.visual,*cName()); return renderable.visual->vis.box; }
const Fbox& CObject::BoundingBox() const
{
	static const Fbox NULL_BOX = Fbox{}.null();
	VERIFY2(renderable.visual, *cName());
	return renderable.visual ? renderable.visual->getVisData().box : NULL_BOX;
}

//----------------------------------------------------------------------
// Class : CXR_Object
// Purpose :
//----------------------------------------------------------------------
CObject::CObject() :
	dwFrame_AsCrow (u32(-1))
{
	// Transform
	Props.storage = 0;
	setID((u16)-1);

	Parent = NULL;

	NameObject = NULL;
	NameSection = NULL;
	NameVisual = NULL;

#ifdef CBULLETMANAGER_EX
    BulletCheckVisual = false;
#endif

#ifdef DEBUG
    dbg_update_shedule = u32(-1) / 2;
    dbg_update_cl = u32(-1) / 2;
#endif
}

CObject::~CObject()
{
	cNameVisual_set(0);
	cName_set(0);
	cNameSect_set(0);
}

void CObject::Load(LPCSTR section)
{
	// Name
	R_ASSERT(section);
	cName_set(section);
	cNameSect_set(section);

	// Visual and light-track
	if (pSettings->line_exist(section, "visual"))
	{
		string_path tmp;
		xr_strcpy(tmp, pSettings->r_string(section, "visual"));
		if (strext(tmp))
			*strext(tmp) = 0;
		xr_strlwr(tmp);

		cNameVisual_set(tmp);
	}
	setVisible(false);

#ifdef CBULLETMANAGER_EX
    BulletCheckVisual = !!READ_IF_EXISTS(pSettings, r_bool, section, "bullet_check_visual", FALSE);
#endif
}

BOOL CObject::net_Spawn(CSE_Abstract* data)
{
	PositionStack.clear();

	VERIFY(_valid(renderable.xform));

	if (0 == Visual() && pSettings->line_exist(cNameSect(), "visual"))
		cNameVisual_set(pSettings->r_string(cNameSect(), "visual"));

	if (0 == collidable.model)
	{
		if (pSettings->line_exist(cNameSect(), "cform"))
		{
			R_ASSERT3(*NameVisual, "Model isn't assigned for object, but cform requisted", *cName());
			collidable.model = xr_new<CCF_Skeleton>(this);
		}
	}

	VERIFY(SpatialComponent->spatial.space);

	spatial_register			();

	if (register_schedule())
		shedule_register();

	// reinitialize flags
	processing_activate();
	setDestroy(false);

	MakeMeCrow();

	return TRUE;
}

void CObject::net_Destroy()
{
	VERIFY(getDestroy());
	xr_delete(collidable.model);
	if (register_schedule())
		shedule_unregister();

	spatial_unregister();
	// setDestroy (true);
	// remove visual
	cNameVisual_set(0);
}

//////////////////////////////////////////////////////////////////////////
const float base_spu_epsP = 0.05f;
const float base_spu_epsR = 0.05f;

void CObject::spatial_update(float eps_P, float eps_R)
{
	if (Props.bDestroy) return;
	//
	BOOL bUpdate = FALSE;
	if (PositionStack.empty())
	{
		// Empty
		bUpdate = TRUE;
		PositionStack.push_back(SavedPosition());
		PositionStack.back().dwTime = Device.dwTimeGlobal;
		PositionStack.back().vPosition = Position();
	}
	else
	{
		if (PositionStack.back().vPosition.similar(Position(), eps_P))
		{
			// Just update time
			PositionStack.back().dwTime = Device.dwTimeGlobal;
		}
		else
		{
			// Register _new_ record
			bUpdate = TRUE;
			if (PositionStack.size() < 4)
			{
				PositionStack.push_back(SavedPosition());
			}
			else
			{
				PositionStack[0] = PositionStack[1];
				PositionStack[1] = PositionStack[2];
				PositionStack[2] = PositionStack[3];
			}
			PositionStack.back().dwTime = Device.dwTimeGlobal;
			PositionStack.back().vPosition = Position();
		}
	}

	if (bUpdate)
	{
		spatial_move();
	}
	else
	{
		if (SpatialComponent->spatial.node_ptr)
		{
			// Object registered!
			if (!fsimilar(Radius(), SpatialComponent->spatial.sphere.R,eps_R))
				spatial_move();
			else
			{
				Fvector C;
				Center(C);
				if (!C.similar(SpatialComponent->spatial.sphere.P,eps_P))
					spatial_move();
			}
			// else nothing to do :_)
		}
	}
}

// Updates
void CObject::UpdateCL()
{
	// consistency check
#ifdef DEBUG
    VERIFY2(_valid(renderable.xform), *cName());

    if (Device.dwFrame == dbg_update_cl) Debug.fatal(DEBUG_INFO, "'UpdateCL' called twice per frame for %s", *cName());
    dbg_update_cl = Device.dwFrame;

    if (Parent && SpatialComponent->spatial.node_ptr)
		Debug.fatal	(DEBUG_INFO,"Object %s has parent but is still registered inside spatial DB",*cName());

    if ((0==collidable.model)&&(SpatialComponent->spatial.type&STYPE_COLLIDEABLE))
		Debug.fatal	(DEBUG_INFO,"Object %s registered as 'collidable' but has no collidable model",*cName());
#endif

	spatial_update(base_spu_epsP * 5, base_spu_epsR * 5);

	// crow
	if (Parent == g_pGameLevel->CurrentViewEntity())
		MakeMeCrow();
	else if (AlwaysTheCrow())
		MakeMeCrow();
	else if (CrowByDistance()) // kt (#945)
	{
		float dist = Device.vCameraPosition.distance_to_sqr(Position());
		if (dist < CROW_RADIUS * CROW_RADIUS)
			MakeMeCrow();
		else if ((Visual() && Visual()->getVisData().hom_frame + 2 > Device.dwFrame) && (dist < CROW_RADIUS2 *
			CROW_RADIUS2))
			MakeMeCrow();
	}
}

void CObject::shedule_Update(u32 T)
{
	// consistency check
	// Msg ("-SUB-:[%x][%s] CObject::shedule_Update",fast_dynamic_cast<void*>(this),*cName());
	ISheduled::shedule_Update(T);
	spatial_update(base_spu_epsP * 1, base_spu_epsR * 1);

	// Always make me crow on shedule-update
	// Makes sure that update-cl called at least with freq of shedule-update
	MakeMeCrow();
	/*
	if (AlwaysTheCrow()) MakeMeCrow ();
	else if (Device.vCameraPosition.distance_to_sqr(Position()) < CROW_RADIUS*CROW_RADIUS) MakeMeCrow ();
	*/
}

void CObject::spatial_register()
{
	Center(SpatialComponent->spatial.sphere.P);
	SpatialComponent->spatial.sphere.R = Radius();
	ISpatialOwner::spatial_register();
}

void CObject::spatial_unregister()
{
	ISpatialOwner::spatial_unregister();
}

void CObject::spatial_move()
{
	if (Props.bDestroy) return;
	Center(SpatialComponent->spatial.sphere.P);
	SpatialComponent->spatial.sphere.R = Radius();
	ISpatialOwner::spatial_move();
}

CObject::SavedPosition CObject::ps_Element(u32 ID) const
{
	VERIFY(ID < ps_Size());
	return PositionStack[ID];
}

void CObject::renderable_Render(IDSGraphManager* DM)
{
	MakeMeCrow();
}

// kt [perf] #880: an item its owner lets go "just before destroy" (the server's reject of the children of an object it
// switches offline or releases) went into the world's space at the owner's place and waited there for its destroy.
// With kt_destroy_budget (or -kt_destroy_per_frame) the destroy queue lets 16 objects go a frame, so the thousands of
// things of a base's boxes lay in one heap for 10-15 s, visible to AI: every stalker that looked there traced each of
// them against all the others (Feel::Vision::o_trace, q_ray over the heap) - the main thread's `wait` 30-1 200 ms a
// frame (GAMMA copy 14.12 and 16.12, Jupiter, 19 300 -> 4 700 objects online). Such an item now stays out of the
// space until it is destroyed, while the queue is capped; without a cap the queue goes whole in a frame, as upstream,
// and nothing changes. -kt_park_leaving 0/1 overrides (A/B); the lines - with -kt_debug.
static bool park_leaving()
{
	static int forced = -2; // -2 not read, -1 by the cap, 0/1 by the key
	if (forced == -2)
	{
		forced = -1;
		if (LPCSTR k = strstr(Core.Params, "-kt_park_leaving "))
			forced = atoi(k + 17) ? 1 : 0;
		if (kt::param("-kt_debug") || forced >= 0)
			Msg("* [kt destroy] things let go by an owner the server let go %s the world's space (#880)",
			    forced < 0 ? "stay out of, while the destroy queue is capped," : forced ? "stay out of" : "go into");
	}
	return forced >= 0 ? forced == 1 : (g_kt_destroy_per_frame || g_kt_destroy_budget_ms > 0.f);
}

static void park_count()
{
	static const bool tell = kt::param("-kt_debug");
	if (!tell)
		return;
	static u32 n = 0, total = 0, last_ms = 0;
	++n;
	++total;
	const u32 now = Device.dwTimeGlobal;
	if (now - last_ms >= 1000)
	{
		Msg("* [kt destroy] %u things kept out of the world's space while they wait for their destroy (%u in all, #880)", n, total);
		n = 0;
		last_ms = now;
	}
}

CObject* CObject::H_SetParent(CObject* new_parent, bool just_before_destroy)
{
	if (new_parent == Parent) return new_parent;

	CObject* old_parent = Parent;

	VERIFY2((new_parent == 0) || (old_parent == 0), "Before set parent - execute H_SetParent(0)");

	// if (Parent) Parent->H_ChildRemove (this);
	if (0 == old_parent) OnH_B_Chield(); // before attach
	else OnH_B_Independent(just_before_destroy); // before detach
	if (new_parent) spatial_unregister();
	else if (!(just_before_destroy && park_leaving() && left_server())) // kt [perf] #880: see park_leaving
		spatial_register();
	else
		park_count();
	Parent = new_parent;
	if (new_parent)
		++CObjectList::kt_parent_gen; // kt [perf] #979: a new parent - its set is gathered again
	if (0 == old_parent) OnH_A_Chield(); // after attach
	else OnH_A_Independent(); // after detach
	// if (Parent) Parent->H_ChildAdd (this);
	MakeMeCrow();
	return old_parent;
}

void CObject::OnH_A_Chield()
{
}

void CObject::OnH_B_Chield()
{
	setVisible(false);
}

void CObject::OnH_A_Independent()
{
	setVisible(true);
}

void CObject::OnH_B_Independent(bool just_before_destroy)
{
}

void CObject::setDestroy(BOOL _destroy)
{
	if (_destroy == (BOOL)Props.bDestroy)
		return;

    if (_destroy)
        setVisible(false);

	Props.bDestroy = _destroy ? 1 : 0;
	if (_destroy)
	{
		g_pGameLevel->Objects.register_object_to_destroy(this);
#ifdef DEBUG
        extern BOOL debug_destroy;
        if (debug_destroy)
            Msg("cl setDestroy [%d][%d]", ID(), Device.dwFrame);
#endif
#ifdef MP_LOGGING
        Msg("cl setDestroy [%d][%d]", ID(), Device.dwFrame);
#endif //#ifdef MP_LOGGING
	}
	else
	{
#ifdef DEBUG
		VERIFY(!g_pGameLevel->Objects.registered_object_to_destroy(this));
#endif
	}
}

Fvector CObject::get_new_local_point_on_mesh(u16& bone_id) const
{
	bone_id = u16(-1);
	return Fvector().random_dir().mul(.7f);
}

Fvector CObject::get_last_local_point_on_mesh(Fvector const& local_point, u16 const bone_id) const
{
	VERIFY(bone_id == u16(-1));

	Fvector result;
	// Fetch data
	Fmatrix mE;
	const Fmatrix& M = XFORM();
	const Fbox& B = CFORM()->getBBox();

	// Build OBB + Ellipse and X-form point
	Fvector c, r;
	Fmatrix T, mR, mS;
	B.getcenter(c);
	B.getradius(r);
	T.translate(c);
	mR.mul_43(M, T);
	mS.scale(r);
	mE.mul_43(mR, mS);
	mE.transform_tiny(result, local_point);

	return result;
}

void CObject::OnChangeVisual()
{
    if (g_pGameLevel)
        g_pGameLevel->Objects.relcase_visual_invoke(this);   
}
