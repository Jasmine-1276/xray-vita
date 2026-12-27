//---------------------------------------------------------------------------
#include 	"stdafx.h"
#pragma hdrstop

#include 	"SkeletonCustom.h"
#include 	"../xrCore/xr_slow.h"

extern int	psSkeletonUpdate;

#ifdef DEBUG
void check_kinematics(CKinematics* _k, LPCSTR s);
#endif

#ifdef XR_PORT
u32		xr_bones_all;		// "profile": every model whose bones were calculated, drawn or not (Stats.cpp)
u64		xr_ticks_bones_all;
#endif
#ifdef XR_PORT
// Bones ahead: the characters drawn in the last picture are most likely in the next one too. While the main thread finds out what
// is in view, the helpers calculate their bones. What it needs before that it does itself, or waits for the one in work.
// Only bones without callbacks, or with those that just read the character's own angles (xr_bones_pure).
#include "../../platform/include/xr_pool.h"
extern thread_local int	xr_holding;					// SkeletonCustom.cpp
int			xr_bones_ahead	= 0;						// "r__bones_ahead"
BoneCallback	xr_bones_pure[3];						// stalker_animation_callbacks.cpp
u32			xr_ahead_done;								// "profile"
static xr_vector<CKinematics*>	xr_next, xr_soon;
static int	xr_list_at, xr_list_closed = 1;
static xr_beside	xr_ahead_beside[2] = {xr_beside("bones"),xr_beside("bones 2")};
static void	xr_ahead_work	(void*)
{
	for (;;)	{
		if (__atomic_load_n(&xr_list_closed,__ATOMIC_ACQUIRE))	return;
		const int	i	= __atomic_fetch_add(&xr_list_at,1,__ATOMIC_RELAXED);
		if (i>=int(xr_soon.size()))	return;
		xr_soon[i]->xr_ahead	();
	}
}
void		xr_bones_end	()							// before anything of them can go
{
	__atomic_store_n		(&xr_list_closed,1,__ATOMIC_RELEASE);
	for (int k=0; k<2; k++)	xr_beside_end(xr_ahead_beside[k]);
	for (u32 k=0; k<xr_soon.size(); k++)	xr_soon[k]->xr_box_take();
	xr_soon.clear_not_free	();
}
void		xr_bones_begin	()							// a picture begins
{
	xr_bones_end			();
	xr_soon.clear_not_free	();
	if (xr_bones_ahead)		for (u32 k=0; k<xr_next.size(); k++)	if (xr_next[k]->xr_ahead_ready())	xr_soon.push_back(xr_next[k]);
	xr_next.clear_not_free	();
	xr_list_at = xr_list_closed	= 0;
	for (int k=0; k<2 && int(xr_soon.size())>k; k++)	xr_beside_go(xr_ahead_beside[k],xr_ahead_work,0);
}
void		xr_bones_drawn	(CKinematics* K)	{ xr_next.push_back(K); }
void		xr_boxes_forget	(CKinematics* K);
void		xr_bones_forget	(CKinematics* K)
{
	if (xr_fixed)	xr_boxes_forget(K);
	if (!xr_list_closed)	xr_bones_end();
	if (!xr_next.empty())	xr_next.erase(std::remove(xr_next.begin(),xr_next.end(),K),xr_next.end());
}
// The bones of these characters now, on this thread and the helpers that have time. Who has unusual callbacks is left for later, as before
static void	xr_bones_part	(void* list, int i)	{ (*(xr_vector<CKinematics*>*)list)[i]->xr_ahead(); }
void ENGINE_API	xr_bones_now	(xr_vector<CKinematics*>& all)
{
	u32				n	= 0;
	for (u32 k=0; k<all.size(); k++)	if (all[k]->xr_ahead_ready())	all[n++] = all[k];
	all.resize		(n);
	if (n<2)		return;									// nothing to share
	xr_pool_run		(xr_bones_part,&all,int(n));
	for (u32 k=0; k<n; k++)	all[k]->xr_box_take();
}
bool		CKinematics::xr_ahead_ready	()
{
	if (!dcast_PKinematicsAnimated() || Update_Callback || Update_Visibility || Device.dwTimeGlobal==__atomic_load_n(&UCalc_Time,__ATOMIC_ACQUIRE))	return false;
	UCalc_mtlock	lock;
	OnCalculateBones		();							// the ends of animations call into the game: here, not on a helper
	return			true;
}
void		CKinematics::xr_ahead	()
{
	int				free	= 0;
	if (!__atomic_compare_exchange_n(&xr_held,&free,1,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))	return;
	bool			good	= Device.dwTimeGlobal!=UCalc_Time && !Update_Visibility;
	for (u32 b=0; good && b<bones->size(); b++)	{
		const CBoneInstance&	B	= bone_instances[b];
		if (B.Callback_overwrite || (B.Callback && B.Callback!=xr_bones_pure[0] && B.Callback!=xr_bones_pure[1] && B.Callback!=xr_bones_pure[2]))	good = false;
	}
	if (good)		{ xr_calculate(); __atomic_add_fetch(&xr_ahead_done,1,__ATOMIC_RELAXED); }
	__atomic_store_n(&xr_held,0,__ATOMIC_RELEASE);
}
#endif
#ifdef XR_PORT
// With "-fixed" (xrCore/FTimer.h): while the drawing and the second thread run side by side, bones "up to 100 ms old" would be older or newer
// depending on which of the two asked first. So then they are always new
extern volatile bool	xr_second_runs;		// device.cpp
bool ENGINE_API	xr_bones_new		()		{ return xr_fixed && xr_second_runs; }
// Nor may the ball around a character change meanwhile: whether he is drawn goes by it. All are taken over when both threads are done
static xrCriticalSection			xr_later_lock;
static xr_vector<CKinematics*>		xr_later;
void			CKinematics::xr_box_later	()		{ xr_later_lock.Enter(); xr_later.push_back(this); xr_later_lock.Leave(); }
void			xr_boxes_take		()		{ for (u32 k=0; k<xr_later.size(); k++) xr_later[k]->xr_box_take(); xr_later.clear_not_free(); }
void			xr_boxes_forget		(CKinematics* K)
{
	xr_later_lock.Enter	();
	xr_later.erase		(std::remove(xr_later.begin(),xr_later.end(),K),xr_later.end());
	xr_later_lock.Leave	();
}
#endif
void CKinematics::CalculateBones			(BOOL bForceExact)
{
#ifdef XR_PORT
	if (xr_bones_new())	bForceExact	= TRUE;
#endif
	// early out.
	// check if the info is still relevant
	// skip all the computations - assume nothing changes in a small period of time :)
#ifdef XR_PORT
	// The time is written first, so whoever sees it also sees that the bones are still being calculated
	if		(Device.dwTimeGlobal == __atomic_load_n(&UCalc_Time,__ATOMIC_ACQUIRE))	{
		for (unsigned n=0; ; n++)	{
			const int	held	= __atomic_load_n(&xr_held,__ATOMIC_ACQUIRE);
			if (!held || (held==2 && xr_holding))									return;	// held by this thread: asked from within
			xr_pool_pause	(n);
		}
	}
	const u64		asked	= xr_slow?CPU::QPC():0;
	UCalc_mtlock	lock	;
	xr_hold			holds	(this);
	if (asked)		xr_slow_note("bones:","waiting for the lock",CPU::QPC()-asked);
	xr_slow_step	whole	("bones:","work");
	if		(Device.dwTimeGlobal == UCalc_Time)										return;	// done ahead meanwhile
#else
	if		(Device.dwTimeGlobal == UCalc_Time)										return;	// early out for "fast" update
	UCalc_mtlock	lock	;
#endif
	OnCalculateBones		();
	if		(!bForceExact && (Device.dwTimeGlobal < (UCalc_Time + UCalc_Interval)))	return;	// early out for "slow" update
	if		(Update_Visibility)									Visibility_Update	();

	_DBG_SINGLE_USE_MARKER;
	// here we have either:
	//	1:	timeout elapsed
	//	2:	exact computation required
#ifdef XR_PORT
	xr_calculate		();
}
void CKinematics::xr_calculate	()
{
	__atomic_store_n	(&UCalc_Time,Device.dwTimeGlobal,__ATOMIC_RELEASE);
#else
	UCalc_Time			= Device.dwTimeGlobal;
#endif
#ifdef XR_PORT
	const u64	xr_began	= CPU::QPC();
	struct xr_count { u64 b; ~xr_count() { xr_bones_all++; xr_ticks_bones_all += CPU::QPC()-b; } } xr_counted = {xr_began};
#endif

	// exact computation
	// Calculate bones
#ifdef DEBUG
	Device.Statistic->Animation.Begin();
#endif

	Bone_Calculate					(bones->at(iRoot),&Fidentity);
#ifdef DEBUG
	check_kinematics				(this, dbg_name.c_str() );
	Device.Statistic->Animation.End	();
#endif

	// Calculate BOXes/Spheres if needed
	UCalc_Visibox++; 
	if (UCalc_Visibox>=psSkeletonUpdate) 
	{
		// mark
#ifdef XR_PORT
		// with "-fixed" (xrCore/FTimer.h) not from the common numbers: how many skeletons are worked out depends on what is in view
		if (xr_fixed)	UCalc_Visibox = -s32((Device.dwFrame*7+u32(bones->size()))%u32(psSkeletonUpdate-1));	else
#endif
		UCalc_Visibox		= -(::Random.randI(psSkeletonUpdate-1));

		// the update itself
		Fbox	Box; Box.invalidate();
		for (u32 b=0; b<bones->size(); b++)
		{
			if			(!LL_GetBoneVisible(u16(b)))		continue;
			Fobb&		obb		= (*bones)[b]->obb;
			Fmatrix&	Mbone	= bone_instances[b].mTransform;
			Fmatrix		Mbox;	obb.xform_get(Mbox);
			Fmatrix		X;		X.mul_43(Mbone,Mbox);
			Fvector&	S		= obb.m_halfsize;

			Fvector			P,A;
			A.set( -S.x,	-S.y,	-S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set( -S.x,	-S.y,	 S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set(  S.x,	-S.y,	 S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set(  S.x,	-S.y,	-S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set( -S.x,	 S.y,	-S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set( -S.x,	 S.y,	 S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set(  S.x, 	 S.y,	 S.z ); X.transform_tiny(P,A); Box.modify(P);
			A.set(  S.x, 	 S.y,	-S.z ); X.transform_tiny(P,A); Box.modify(P);
		}
	if(bones->size())
	{
		// previous frame we have updated box - update sphere
#ifdef XR_PORT
		if (xr_bones_new())	{ xr_box.set(Box); xr_box_new = true; xr_box_later(); }	else
		if (__atomic_load_n(&xr_held,__ATOMIC_RELAXED)==1)	{ xr_box.set(Box); xr_box_new = true; }
		else	{
		xr_box_new			= false;
#else
		{
#endif
		vis.box.min			= (Box.min);
		vis.box.max			= (Box.max);
		vis.box.getsphere	(vis.sphere.P,vis.sphere.R);
		}
	}
#ifdef DEBUG
		// Validate
		VERIFY3	(_valid(vis.box.min)&&_valid(vis.box.max),	"Invalid bones-xform in model", dbg_name.c_str());
		if(vis.sphere.R>1000.f)
		{
			for(u16 ii=0; ii<LL_BoneCount();++ii){
				Fmatrix tr;

				tr = LL_GetTransform(ii);
				Log("bone ",LL_BoneName_dbg(ii));
				Log("bone_matrix",tr);
			}
			Log("end-------");
		}
		VERIFY3	(vis.sphere.R<1000.f,						"Invalid bones-xform in model", dbg_name.c_str());
#endif
	}

	//
	xr_slow_step	feet("bones:","feet");
	if (Update_Callback)	Update_Callback(this);
}

#ifdef DEBUG
void check_kinematics(CKinematics* _k, LPCSTR s)
{
	CKinematics* K = _k;
	Fmatrix&	MrootBone		= K->LL_GetBoneInstance(K->LL_GetBoneRoot()).mTransform;
	if(MrootBone.c.y >10000)
	{	
		Msg("all bones transform:--------[%s]",s);
		
		for(u16 ii=0; ii<K->LL_BoneCount();++ii){
			Fmatrix tr;

			tr = K->LL_GetTransform(ii);
			Log("bone ",K->LL_BoneName_dbg(ii));
			Log("bone_matrix",tr);
		}
		Log("end-------");
		VERIFY3(0,"check_kinematics failed for ", s);
	}
}
#endif

void CKinematics::Bone_Calculate	(CBoneData* bd, Fmatrix *parent)
{
	u16 SelfID						= bd->GetSelfID();
    if (LL_GetBoneVisible(SelfID)){
		CBoneInstance& INST			= LL_GetBoneInstance(SelfID);
        if (INST.Callback_overwrite){
			if (INST.Callback)		INST.Callback(&INST);
        } else {
            // Build matrix
            INST.mTransform.mul_43	(*parent,bd->bind_transform);
            if (INST.Callback)		INST.Callback(&INST);
        }
        INST.mRenderTransform.mul_43(INST.mTransform,bd->m2b_transform);

        // Calculate children
        for (xr_vector<CBoneData*>::iterator C=bd->children.begin(); C!=bd->children.end(); C++)
			Bone_Calculate			(*C,&INST.mTransform);
	}
}
