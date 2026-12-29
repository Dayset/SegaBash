/* Articulated cuboids, fixed 60 Hz. The joints form a tree in the
 * pelvis frame, so links never stretch. The whole figure then moves as
 * one body of changing shape: linear momentum at the mass centre and
 * angular momentum about it are the state, and floor contacts are the
 * only thing that can change them (besides gravity). Tucking therefore
 * speeds a spin up, swinging a limb turns the trunk the other way, and
 * a planted foot moves the hips instead of sliding.
 *
 * Distances are 1/4096 m, axes Q14, velocities Q16 per tick. Scratch is
 * shared by sequential ROM calls, never stored in the replay or
 * allocated on the 68k stack. */
#ifdef SGDK_GCC
/* Found by timing the turn physics with 49 flag sets, docs/spike.md. Only
 * for this file: the drawing code gets slower with them. */
#pragma GCC optimize ("no-if-conversion", "no-inline-functions", "no-tree-pre", \
                      "no-tree-ter", "no-tree-vrp", "no-tree-dominator-opts")
#endif
#include "boxes.h"
#include "rom_tables.h"

typedef int16_t I;
typedef int32_t L;
typedef struct { I x,y,z; } V;
typedef struct { V axis[3]; } Basis;
typedef struct { V center, low, high; Basis r; } SbBox;
/* A pose is five groups: trunk, two arms, two legs. A group whose
 * joints did not move is copied, along with its sums. */
enum { TRUNK, R_ARM, L_ARM, R_LEG, L_LEG, GROUPS };
typedef struct {
    I key[SB_JOINT_COUNT];
    uint8_t valid, still;      /* still: groups shared with the pose before */
    uint8_t sized, weighed;    /* one bit per group */
    SbBox box[BOX_COUNT];
    V pt[SB_POINT_COUNT], com;
    V pivot[SB_JOINT_COUNT], axis[SB_JOINT_COUNT];
    L first[GROUPS][3], moment[GROUPS][6]; /* mass times distance, and squared */
    I inverse[6];              /* of the inertia, xx yy zz xy xz yz, Q8 */
    I spread;                  /* limbs out, about 220 in guard, 90 tucked */
} Pose;
/* Recent joint poses, in the pelvis frame. The one a tick starts from
 * is kept while the next is worked out. */
static Pose pool[3];
static const Pose *keep;
static uint8_t newest;

#define M(v) ((v)*4)      /* table lengths are 1/1024 m */
static const V half[BOX_COUNT] = {
    {M(94),M(78),M(161)}, {M(76),M(68),M(97)}, {M(106),M(176),M(174)}, {M(96),M(108),M(96)},
    {M(55),M(85),M(54)}, {M(47),M(164),M(46)}, {M(61),M(66),M(57)},
    {M(55),M(85),M(54)}, {M(47),M(164),M(46)}, {M(61),M(66),M(57)},
    {M(68),M(185),M(67)}, {M(56),M(169),M(54)}, {M(119),M(56),M(61)},
    {M(68),M(185),M(67)}, {M(56),M(169),M(54)}, {M(119),M(56),M(61)}
};
/* Firm core of each box. Ribs curve and flesh gives, so the body only
 * stops itself here, well inside the outline that meets the floor. */
static const V core[BOX_COUNT] = {
    {M(70),M(65),M(115)}, {M(55),M(55),M(70)}, {M(60),M(140),M(100)}, {M(75),M(90),M(75)},
    {M(38),M(60),M(38)}, {M(45),M(140),M(45)}, {M(58),M(58),M(58)},
    {M(38),M(60),M(38)}, {M(45),M(140),M(45)}, {M(58),M(58),M(58)},
    {M(45),M(150),M(45)}, {M(38),M(145),M(38)}, {M(100),M(42),M(45)},
    {M(45),M(150),M(45)}, {M(38),M(145),M(38)}, {M(100),M(42),M(45)}
};
/* Centre to corner. */
static const I size_of[BOX_COUNT] = {
    M(203),M(142),M(270),M(174), M(115),M(177),M(107),M(115),M(177),M(107),
    M(209),M(187),M(146),M(209),M(187),M(146)
};
/* Segment masses in 1/128 of the body, from Dempster's human segment
 * fractions: trunk and head 72, each arm 7, each leg 21. In guard the
 * mass centre sits just below the navel. */
static const I mass[BOX_COUNT] = {18,17,27,10, 4,2,1,4,2,1, 13,6,2,13,6,2};
/* Second moment along each box axis, mass*half^2/3, 1/1024 m^2. The
 * short axes of slim limbs are dropped here and lumped in THIN. */
static const uint8_t second[BOX_COUNT][3] = {
    {52,36,152}, {32,26,52}, {99,255,255}, {30,38,30},
    {0,9,0}, {0,18,0}, {0,0,0}, {0,9,0}, {0,18,0}, {0,0,0},
    {20,145,19}, {0,56,0}, {9,0,0}, {20,145,19}, {0,56,0}, {9,0,0}
};
#define THIN 19
/* Inertia of a box about a cross axis through its own centre. */
static const L own[BOX_COUNT] = {
    140775,69227,465588,69600, 13594,19372,2614,13594,19372,2614,
    168053,63174,8051,168053,63174,8051
};
static const uint8_t group[BOX_COUNT] = {
    TRUNK,TRUNK,TRUNK,TRUNK, R_ARM,R_ARM,R_ARM, L_ARM,L_ARM,L_ARM,
    R_LEG,R_LEG,R_LEG, L_LEG,L_LEG,L_LEG
};
/* Boxes carried by each joint. */
static const uint16_t parts[SB_JOINT_COUNT] = {
    0x0008, 0x03fc, 0x0070, 0x0070, 0x0060, 0x0040,
    0x0380, 0x0380, 0x0300, 0x0200, 0x1c00, 0x1c00, 0x1800, 0x1000,
    0xe000, 0xe000, 0xc000, 0x8000
};
/* Range of motion and guard in degrees, top speed in degrees per tick
 * (x60 for degrees per second) and motor torque in N m for a 70 kg
 * fighter. A motor that also has to move the body speeds up more
 * slowly than one swinging a free limb. */
typedef struct { I min, max, guard, rate, torque; } Range;
static const Range range[SB_JOINT_COUNT] = {
    {-45,50,0,5,50}, {-28,110,0,5,300},
#define ARM {-48,110,12,8,130}, {-60,180,19,12,130}, {0,150,79,16,80}, {-60,70,10,10,20}
    ARM, ARM,
#undef ARM
#define LEG {-25,75,0,6,200}, {-40,120,5,10,450}, {0,150,11,16,450}, {-50,30,6,11,300}
    LEG, LEG
#undef LEG
};
/* Air. Still pressure pushes equally from all sides and cancels, so
 * only the rush of air past the body is felt: it grows with the square
 * of the speed. Indexed by speed over 512, for an average pose. About
 * four times real air, or it would be lost at this scale. */
static const I air[64] = {
    0,0,0,1,2,2,3,5,6,8,10,11,14,16,19,21,
    24,27,31,34,38,42,46,50,55,59,64,69,74,80,86,91,
    97,103,110,116,123,130,137,144,152,160,168,176,184,192,201,210,
    219,228,238,247,257,267,277,287,298,309,320,331,342,353,365,377,
};
static const Basis identity = {{{16384,0,0},{0,16384,0},{0,0,16384}}};
/* Sine knots every degree, Q14. tools/gen_tables.py interpolates them
 * into sin_quarter (src/rom_tables.h); kept here as the source. */
#ifdef SB_TABLE_CHECK
static const I sine[92] = {
    0,286,572,857,1143,1428,1713,1997,2280,2563,2845,3126,
    3406,3686,3964,4240,4516,4790,5063,5334,5604,5872,6138,6402,
    6664,6924,7182,7438,7692,7943,8192,8438,8682,8923,9162,9397,
    9630,9860,10087,10311,10531,10749,10963,11174,11381,11585,11786,11982,
    12176,12365,12551,12733,12911,13085,13255,13421,13583,13741,13894,14044,
    14189,14330,14466,14598,14726,14849,14968,15082,15191,15296,15396,15491,
    15582,15668,15749,15826,15897,15964,16026,16083,16135,16182,16225,16262,
    16294,16322,16344,16362,16374,16382,16384,16382
};
#endif

/* Forced muls.w and divs.w: GCC otherwise falls back to the 32-bit
 * library calls for some of these after inlining. */
static __attribute__((always_inline)) inline L mul(I a,I b)
{
#ifdef SGDK_GCC
    L r;
    __asm__("muls.w %2,%0" : "=d"(r) : "0"(b), "dm"(a) : "cc");
    return r;
#else
    return (L)a*b;
#endif
}
static inline I quot(L a,I b)
{
#ifdef SGDK_GCC
    __asm__("divs.w %1,%0" : "+d"(a) : "d"(b) : "cc");
    return (I)a;
#else
    return (I)(a/b);
#endif
}
/* Q14 rescale as a short shift and a swap. */
static inline I q(L a) { return (I)((uint32_t)((a+8192)*4)>>16); }
static inline I ab(I a) { return a<0 ? (I)-a : a; }
static inline L lab(L a) { return a<0 ? -a : a; }
static inline I clamp(L a,I lo,I hi) { return a<lo?lo:a>hi?hi:(I)a; }
static inline I sat(L a) { return clamp(a,-32767,32767); }
static inline V v(I x,I y,I z) { V a={x,y,z}; return a; }
static inline V add(V a,V b) { return v(a.x+b.x,a.y+b.y,a.z+b.z); }
static inline V sub(V a,V b) { return v(a.x-b.x,a.y-b.y,a.z-b.z); }
static inline V scale(V a,I b) { return v(q(mul(a.x,b)),q(mul(a.y,b)),q(mul(a.z,b))); }
static inline L wide(V a,V b) { return mul(a.x,b.x)+mul(a.y,b.y)+mul(a.z,b.z); }
static inline I dot(V a,V b) { return q(wide(a,b)); }
static V cross(V a,V b) {
    return v(q(mul(a.y,b.z)-mul(a.z,b.y)),q(mul(a.z,b.x)-mul(a.x,b.z)),
             q(mul(a.x,b.y)-mul(a.y,b.x)));
}
/* Root frame to world and back. Rows are the world axes. */
static inline V world(const V *row,V a) { return v(dot(row[0],a),dot(row[1],a),dot(row[2],a)); }
static V local(const V *row,V a)
{
    return v(q(mul(row[0].x,a.x)+mul(row[1].x,a.y)+mul(row[2].x,a.z)),
             q(mul(row[0].y,a.x)+mul(row[1].y,a.y)+mul(row[2].y,a.z)),
             q(mul(row[0].z,a.x)+mul(row[1].z,a.y)+mul(row[2].z,a.z)));
}
#ifdef SB_TABLE_CHECK
I sb_sin16_interp(I a)
{
    I i=a>>6;
    return sine[i]+(I)((mul(sine[i+1]-sine[i],a&63)+32)>>6);
}
I sb_sin16_table(I a) { return sin_quarter[a]; }
#endif
static I sin16(I a)
{
    I sign=1, i;
    if(a<0) { a=-a; sign=-1; }
    if(a>=180*BOX_DEG) { a-=180*BOX_DEG; sign=-sign; }
    if(a>90*BOX_DEG) a=180*BOX_DEG-a;
    /* ROM table of the knot interpolation, same values. */
    i=sin_quarter[a];
    return sign<0?-i:i;
}
static void rotate(Basis *r,int axis,I angle)
{
    int i=axis==2?0:axis+1, j=axis==0?2:axis-1;
    V x=r->axis[i], y=r->axis[j];
    I s, c;
    if(!angle) return;
    s=sin16(angle); c=sin16(angle+90*BOX_DEG);
#define TURN(k) r->axis[i].k=q(mul(x.k,c)+mul(y.k,s)); r->axis[j].k=q(mul(y.k,c)-mul(x.k,s))
    TURN(x); TURN(y); TURN(z);
#undef TURN
}
static V offset(V o,const Basis *r,I x,I y,I z)
{
    if(x) o=add(o,scale(r->axis[0],M(x)));
    if(y) o=add(o,scale(r->axis[1],M(y)));
    if(z) o=add(o,scale(r->axis[2],M(z)));
    return o;
}
static void hinge(Pose *p,Basis *r,V pivot,int j,int axis,int sign,I angle)
{
    p->pivot[j]=pivot;
    p->axis[j]=sign>0?r->axis[axis]:sub(v(0,0,0),r->axis[axis]);
    rotate(r,axis,sign>0?angle:-angle);
}
static void place(Pose *p,int id,const Basis *r,V center)
{
    p->box[id].r=*r; p->box[id].center=center;
}

static void build_arm(Pose *p,const I *a,int side,const Basis *chest)
{
    int s=side?1:-1, id=BOX_R_UPPER+3*side, pt=SB_R_SHOULDER+4*side, k=SB_J_R_PEC+4*side;
    V j=p->pt[pt]=offset(p->pt[SB_CHEST],chest,-19,65,s*224);
    Basis r=*chest;
    /* Blend out the guard's inward yaw as the arms lift.
     * Explicit pec adduction still brings the hands together. */
    I lift=clamp(a[k+1]-20*BOX_DEG,0,60*BOX_DEG);
    I yaw=a[k]-quot(mul(range[k].guard,lift),60);
    hinge(p,&r,j,k,1,s,yaw);
    /* Clear the ribs in guard, then unwind the arm splay
     * before the extended arm reaches vertical. */
    rotate(&r,0,-s*clamp(quot((L)180*BOX_DEG-a[k+1],6),0,14*BOX_DEG));
    hinge(p,&r,j,k+1,2,1,a[k+1]);
    place(p,id,&r,offset(j,&r,0,-94,0));
    j=p->pt[pt+1]=offset(j,&r,0,-188,0);
    hinge(p,&r,j,k+2,2,1,a[k+2]);
    place(p,id+1,&r,offset(j,&r,0,-176,0));
    j=p->pt[pt+2]=offset(j,&r,0,-352,0);
    hinge(p,&r,j,k+3,2,1,a[k+3]);
    p->pt[pt+3]=offset(j,&r,0,-84,0);
    place(p,id+2,&r,p->pt[pt+3]);
}
static void build_leg(Pose *p,const I *a,int side)
{
    int s=side?1:-1, id=BOX_R_THIGH+3*side, pt=SB_R_HIP+4*side, k=SB_J_R_GLUTE+4*side;
    V j=p->pt[pt]=v(M(32),M(-57),M(s*134));
    Basis r=identity;
    hinge(p,&r,j,k+1,2,1,a[k+1]);
    hinge(p,&r,j,k,0,-s,a[k]);
    place(p,id,&r,offset(j,&r,0,-192,0));
    j=p->pt[pt+1]=offset(j,&r,0,-384,0);
    hinge(p,&r,j,k+2,2,-1,a[k+2]);
    place(p,id+1,&r,offset(j,&r,0,-176,0));
    j=p->pt[pt+2]=offset(j,&r,0,-352,0);
    hinge(p,&r,j,k+3,2,1,a[k+3]);
    /* Keep the ankle over the heel, with a shallow toe drop. */
    p->pt[pt+3]=offset(j,&r,134,-24,0);
    place(p,id+2,&r,offset(j,&r,65,-63,0));
}
static void build_trunk(Pose *p,const I *a)
{
    Basis chest=identity, r=identity;
    V o=v(0,0,0), j;
    /* Share forward flexion across the lower trunk and chest.
     * The chest angle is absolute relative to the pelvis. */
    I bend=a[SB_J_ABS]>0 ? quot(mul(a[SB_J_ABS],2),5) : 0;
    p->pt[SB_PELVIS]=o;
    place(p,BOX_PELVIS,&identity,o);
    rotate(&r,2,-bend);
    j=p->pt[SB_LUMBAR]=offset(o,&r,32,154,0);
    place(p,BOX_ABDOMEN,&r,offset(o,&r,16,91,0));
    /* For a 40/60 split the upper body's effective pivot lies
     * 60% of the way from the pelvis to the lumbar anchor. */
    hinge(p,&chest,bend ? scale(j,9830) : j,SB_J_ABS,2,-1,a[SB_J_ABS]);
    p->pt[SB_CHEST]=offset(j,&chest,51,301,0);
    place(p,BOX_CHEST,&chest,offset(j,&chest,41,264,0));
    j=p->pt[SB_NECK]=offset(j,&chest,32,494,0);
    r=chest;
    hinge(p,&r,j,SB_J_NECK,2,-1,a[SB_J_NECK]);
    p->pt[SB_HEAD]=offset(j,&r,33,95,0);
    place(p,BOX_HEAD,&r,p->pt[SB_HEAD]);
}
/* First box, joint and point of each limb. Points also cover the
 * trunk, which has five of them and two joints. */
static const uint8_t limb_box[GROUPS]={0,BOX_R_UPPER,BOX_L_UPPER,BOX_R_THIGH,BOX_L_THIGH};
static const uint8_t limb_joint[GROUPS]={0,SB_J_R_PEC,SB_J_L_PEC,SB_J_R_GLUTE,SB_J_L_GLUTE};
static const uint8_t limb_point[GROUPS]={0,SB_R_SHOULDER,SB_L_SHOULDER,SB_R_HIP,SB_L_HIP};
static void build(Pose *p,const I *a,const Pose *old)
{
    int g,i;
    L x=64,y=64,z=64;
    for(i=0;i<SB_JOINT_COUNT;i++) p->key[i]=a[i];
    p->valid=1; p->still=p->sized=p->weighed=0;
    for(g=0;g<GROUPS;g++) {
        int same=old->valid, k=limb_joint[g], n=g?k+4:2, b=limb_box[g], end=g?b+3:4;
        if(g==R_ARM || g==L_ARM) same=same && a[SB_J_ABS]==old->key[SB_J_ABS];
        for(i=k;same && i<n;i++) same=a[i]==old->key[i];
        if(same) {
            for(i=k;i<n;i++) { p->pivot[i]=old->pivot[i]; p->axis[i]=old->axis[i]; }
            for(i=b;i<end;i++) p->box[i]=old->box[i];
            for(i=limb_point[g], n=g?i+4:5;i<n;i++) p->pt[i]=old->pt[i];
            for(i=0;i<3;i++) p->first[g][i]=old->first[g][i];
            for(i=0;i<6;i++) p->moment[g][i]=old->moment[g][i];
            p->still|=1<<g;
            p->sized|=old->sized&(1<<g); p->weighed|=old->weighed&(1<<g);
        } else {
            L u=0,w=0,q=0;
            if(g==TRUNK) build_trunk(p,a);
            else if(g<R_LEG) build_arm(p,a,g-R_ARM,&p->box[BOX_CHEST].r);
            else build_leg(p,a,g-R_LEG);
            for(i=b;i<end;i++) {
                V c=p->box[i].center;
                u+=mul(c.x,mass[i]); w+=mul(c.y,mass[i]); q+=mul(c.z,mass[i]);
            }
            p->first[g][0]=u; p->first[g][1]=w; p->first[g][2]=q;
        }
        x+=p->first[g][0]; y+=p->first[g][1]; z+=p->first[g][2];
    }
    p->com=v(x>>7,y>>7,z>>7);
}
static Pose *fit(const I *a)
{
    int n,i,last=newest;
    for(n=0;n<3;n++) {
        Pose *p=&pool[n];
        if(!p->valid) continue;
        for(i=0;i<SB_JOINT_COUNT && p->key[i]==a[i];i++) ;
        if(i==SB_JOINT_COUNT) { newest=n; return p; }
    }
    do newest=newest==2?0:newest+1; while(&pool[newest]==keep || newest==last);
    build(&pool[newest],a,&pool[last]);
    return &pool[newest];
}

/* Inverse of the inertia about the mass centre. Only the joint pose
 * matters, so a held shape is weighed once. */
#define WHOLE 0x80
static void weigh(Pose *p)
{
    L s[6], c[6], big, det;
    I t[6], C[6], rec;
    int g,i,k,e;
    if(p->weighed&WHOLE) return;
    for(i=0;i<3;i++) { s[i]=(L)THIN*1024; s[i+3]=0; }
    for(g=0;g<GROUPS;g++) {
        L *w=p->moment[g];
        if(!(p->weighed&(1<<g))) {
            int end=g?limb_box[g]+3:4;
            for(i=0;i<6;i++) w[i]=0;
            for(i=limb_box[g];i<end;i++) {
                const SbBox *b=&p->box[i];
                V r=b->center, a;
                I n=mass[i];
                r=v((r.x+2)>>2,(r.y+2)>>2,(r.z+2)>>2);
                a=v(mul(r.x,n),mul(r.y,n),mul(r.z,n));
                w[0]+=mul(a.x,r.x); w[1]+=mul(a.y,r.y); w[2]+=mul(a.z,r.z);
                w[3]+=mul(a.x,r.y); w[4]+=mul(a.x,r.z); w[5]+=mul(a.y,r.z);
                for(k=0;k<3;k++) if(second[i][k]) {
                    n=second[i][k];
                    r=b->r.axis[k];
                    a=v(mul(r.x,n)>>10,mul(r.y,n)>>10,mul(r.z,n)>>10);
                    w[0]+=mul(a.x,r.x)>>8; w[1]+=mul(a.y,r.y)>>8; w[2]+=mul(a.z,r.z)>>8;
                    w[3]+=mul(a.x,r.y)>>8; w[4]+=mul(a.x,r.z)>>8; w[5]+=mul(a.y,r.z)>>8;
                }
            }
        }
        for(i=0;i<6;i++) s[i]+=w[i];
    }
    p->weighed=0xff;
    { /* from the pelvis to the mass centre */
        V o=p->com;
        s[0]-=mul(o.x,o.x)*8; s[1]-=mul(o.y,o.y)*8; s[2]-=mul(o.z,o.z)*8;
        s[3]-=mul(o.x,o.y)*8; s[4]-=mul(o.x,o.z)*8; s[5]-=mul(o.y,o.z)*8;
    }
    t[0]=sat((s[1]+s[2])>>12); t[1]=sat((s[0]+s[2])>>12); t[2]=sat((s[0]+s[1])>>12);
    for(i=3;i<6;i++) t[i]=sat(-s[i]>>12);
    p->spread=((L)t[0]+t[1]+t[2])>>6;
    c[0]=mul(t[1],t[2])-mul(t[5],t[5]);
    c[1]=mul(t[0],t[2])-mul(t[4],t[4]);
    c[2]=mul(t[0],t[1])-mul(t[3],t[3]);
    c[3]=mul(t[4],t[5])-mul(t[3],t[2]);
    c[4]=mul(t[3],t[5])-mul(t[4],t[1]);
    c[5]=mul(t[3],t[4])-mul(t[0],t[5]);
    big=c[0]|c[1]|c[2];
    for(e=0;big>32767;e++) big>>=1;
    for(i=0;i<6;i++) C[i]=(I)(c[i]>>e);
    det=mul(t[0],C[0])+mul(t[3],C[3])+mul(t[4],C[4]);
    if(det<16384) det=16384;
    for(e=6;det>32767;e++) det>>=1;
    rec=(I)clamp(det==16384?32767:quot(536870912L,(I)det),1,32767);
    for(i=0;i<6;i++) p->inverse[i]=sat(mul(C[i],rec)>>e);
}
static inline L row3(I a,I b,I c,V d) { return mul(a,d.x)+mul(b,d.y)+mul(c,d.z); }
/* Spin to turning rate, Q16 radians. Capped at 16 degrees a tick per
 * axis, so that it can be turned to any frame without overflow. */
#define FASTEST 18900
static V turning(const Pose *p,V a)
{
    const I *m=p->inverse;
    return v(clamp(row3(m[0],m[3],m[4],a)>>10,-FASTEST,FASTEST),
             clamp(row3(m[3],m[1],m[5],a)>>10,-FASTEST,FASTEST),
             clamp(row3(m[4],m[5],m[2],a)>>10,-FASTEST,FASTEST));
}

/* Angular momentum, Q18, of the limbs moving from pose a to pose b
 * about their mass centre while the root frame stands still. */
static V internal(const Pose *a,const Pose *b)
{
    L x=0,y=0,z=0;
    V shift=sub(a->com,b->com);
    int g,i,k;
    for(g=0;g<GROUPS;g++) {
        int end=g?limb_box[g]+3:4;
        for(i=g?limb_joint[g]:0, k=g?i+4:2;i<k && a->key[i]==b->key[i];i++) ;
        if(i==k && (g==TRUNK || g>=R_LEG || a->key[SB_J_ABS]==b->key[SB_J_ABS])) {
            /* Unmoved: the whole group shifts against the mass centre. */
            I n=g==TRUNK?72:g<R_LEG?7:21;
            V r=v((a->first[g][0]-mul(a->com.x,n))>>4,(a->first[g][1]-mul(a->com.y,n))>>4,
                  (a->first[g][2]-mul(a->com.z,n))>>4);
            x+=(mul(r.y,shift.z)-mul(r.z,shift.y))>>2;
            y+=(mul(r.z,shift.x)-mul(r.x,shift.z))>>2;
            z+=(mul(r.x,shift.y)-mul(r.y,shift.x))>>2;
            continue;
        }
        for(i=limb_box[g];i<end;i++) {
            const SbBox *p=&a->box[i], *o=&b->box[i];
            V r=sub(p->center,a->com), d=add(sub(o->center,p->center),shift);
            I n=mass[i];
            d=v(mul(d.x,n),mul(d.y,n),mul(d.z,n));
            x+=(mul(r.y,d.z)-mul(r.z,d.y))>>6;
            y+=(mul(r.z,d.x)-mul(r.x,d.z))>>6;
            z+=(mul(r.x,d.y)-mul(r.y,d.x))>>6;
            for(k=0;k<3;k++) if(second[i][k]) {
                V e=cross(p->r.axis[k],o->r.axis[k]);
                n=second[i][k];
                x+=mul(e.x,n)>>6; y+=mul(e.y,n)>>6; z+=mul(e.z,n)>>6;
            }
        }
    }
    return v(sat(x>>7),sat(y>>7),sat(z>>7));
}

/* AABB broad phase, then both sets of face normals and all nine
 * edge cross products. Reject angular moves into non-neighbour boxes. */
static void size(Pose *p)
{
    int i;
    for(i=0;i<BOX_COUNT;i++) if(!(p->sized&(1<<group[i]))) {
        SbBox *b=&p->box[i];
        const V *r=b->r.axis;
        V h=core[i], e;
#define EXT(k) q(mul(ab(r[0].k),h.x)+mul(ab(r[1].k),h.y)+mul(ab(r[2].k),h.z))
        e=v(EXT(x),EXT(y),EXT(z));
#undef EXT
        b->low=sub(b->center,e); b->high=add(b->center,e);
    }
    p->sized=0xff;
}
static I radius(const SbBox *b,V h,V n)
{
    return q(mul(ab(dot(n,b->r.axis[0])),h.x)+
             mul(ab(dot(n,b->r.axis[1])),h.y)+
             mul(ab(dot(n,b->r.axis[2])),h.z));
}
/* Separating axes of two boxes: three faces each, then the nine edge
 * pairs, all from the one matrix of axis cosines. The shallowest face
 * gives the way out, from box i towards box j. */
static int overlap(const Pose *p,int i,int j,V *out)
{
    static const uint8_t next[3]={1,2,0}, last[3]={2,0,1};
    const SbBox *a=&p->box[i], *b=&p->box[j];
    const I *h=&core[i].x, *g=&core[j].x;
    V d=sub(b->center,a->center);
    I c[3][3], n[3][3], t[3], depth, least=32767;
    int k,l;
    for(k=0;k<3;k++) {
        V e=a->r.axis[k];
        t[k]=dot(d,e);
        for(l=0;l<3;l++) { I w=dot(e,b->r.axis[l]); c[k][l]=w; n[k][l]=ab(w); }
        depth=h[k]+q(mul(n[k][0],g[0])+mul(n[k][1],g[1])+mul(n[k][2],g[2]))-ab(t[k]);
        if(depth<=0) return 0;
        if(depth<least) { least=depth; *out=t[k]<0?sub(v(0,0,0),e):e; }
    }
    for(l=0;l<3;l++) {
        I s=q(mul(c[0][l],t[0])+mul(c[1][l],t[1])+mul(c[2][l],t[2]));
        depth=g[l]+q(mul(n[0][l],h[0])+mul(n[1][l],h[1])+mul(n[2][l],h[2]))-ab(s);
        if(depth<=0) return 0;
        if(depth<least) { least=depth; *out=s<0?sub(v(0,0,0),b->r.axis[l]):b->r.axis[l]; }
    }
    for(k=0;k<3;k++) for(l=0;l<3;l++) {
        int k1=next[k], k2=last[k], l1=next[l], l2=last[l];
        if(n[k][l]>16300) continue;   /* parallel edges: faces decide */
        if(lab(mul(t[k2],c[k1][l])-mul(t[k1],c[k2][l]))>=
           mul(h[k1],n[k2][l])+mul(h[k2],n[k1][l])+mul(g[l1],n[k][l2])+mul(g[l2],n[k][l1])) return 0;
    }
    return 1;
}
/* Later boxes each one is joined to, or rests beside. */
static const uint16_t beside[BOX_COUNT] = {
    0x2402, 0x2404, 0x0098, 0, 0x0020, 0x0040, 0, 0x0100, 0x0200, 0,
    0x0800, 0x1000, 0, 0x4000, 0x8000, 0
};
/* Boxes with no moving joint between them keep their spacing. */
static void groups(uint8_t *g,const I *a,const I *old)
{
    int i,k;
#define MOVED(j) (a[j]!=old[j])
    g[0]=0;
    g[1]=MOVED(SB_J_ABS)?1:0;
    g[2]=MOVED(SB_J_ABS)?2:0;
    g[3]=MOVED(SB_J_NECK)?3:g[2];
    for(i=4,k=2;i<BOX_COUNT;i+=3,k+=4) {
        g[i]=MOVED(k)||MOVED(k+1)?i:i<BOX_R_THIGH?g[2]:0;
        g[i+1]=MOVED(k+2)?i+1:g[i];
        g[i+2]=MOVED(k+3)?i+2:g[i+1];
    }
#undef MOVED
}
static Pose *resolve(sb_box_motion *m,const I *old)
{
    uint8_t g[BOX_COUNT];
    V out={0,0,0};
    int pass,i,j,k;
    Pose *p=fit(m->angle);
    groups(g,m->angle,old);
    for(pass=0;pass<2;pass++) {
        int blocked=0;
        size(p);
        for(i=0;i<BOX_COUNT-1;i++) {
            const SbBox *c=&p->box[i], *b=c;
            uint8_t mine=g[i];
            for(j=i+1;j<BOX_COUNT;j++) {
                uint16_t pair;
                b++;
                if(g[j]==mine || b->low.y>=c->high.y || c->low.y>=b->high.y ||
                   b->low.z>=c->high.z || c->low.z>=b->high.z ||
                   b->low.x>=c->high.x || c->low.x>=b->high.x) continue;
                if((beside[i]>>j)&1 || !overlap(p,i,j,&out)) continue;
                pair=(uint16_t)((1u<<i)|(1u<<j));
                for(k=0;k<SB_JOINT_COUNT;k++) {
                    uint16_t bits=parts[k] & pair;
                    L way;
                    if(!bits || bits==pair || m->angle[k]==old[k]) continue;
                    /* Stop what presses the two together. Motion along
                     * or away from each other goes on. */
                    way=wide(out,cross(p->axis[k],sub(p->box[bits>>i&1?i:j].center,p->pivot[k])));
                    if((m->speed[k]<0)!=(bits>>i&1)) way=-way;
                    if(way>=0) continue;
                    m->speed[k]=pass ? 0 : m->speed[k]/2;
                    m->angle[k]=old[k]+m->speed[k];
                    blocked=1;
                }
            }
        }
        if(!blocked) break;
        p=fit(m->angle);
    }
    return p;
}

/* World axes in the root frame. */
static void orient(const L *turn,V *row)
{
    I w=(I)((turn[0]+32768)>>16), x=(I)((turn[1]+32768)>>16);
    I y=(I)((turn[2]+32768)>>16), z=(I)((turn[3]+32768)>>16);
    L xx=mul(x,x), yy=mul(y,y), zz=mul(z,z), xy=mul(x,y), xz=mul(x,z),
      yz=mul(y,z), wx=mul(w,x), wy=mul(w,y), wz=mul(w,z);
#define TWO(a) ((I)(((a)+4096)>>13))
    row[0]=v(16384-TWO(yy+zz),TWO(xy-wz),TWO(xz+wy));
    row[1]=v(TWO(xy+wz),16384-TWO(xx+zz),TWO(yz-wx));
    row[2]=v(TWO(xz-wy),TWO(yz+wx),16384-TWO(xx+yy));
#undef TWO
}
/* Turn by a world-frame rate, Q16 radians. The quaternion keeps 16
 * more bits than its products use, so slow falls are not lost. */
static void spin_by(L *turn,V r)
{
    I h[4];
    L d[4], n=0;
    int i;
    for(i=0;i<4;i++) h[i]=(I)((turn[i]+32768)>>16);
    d[0]=-mul(h[1],r.x)-mul(h[2],r.y)-mul(h[3],r.z);
    d[1]= mul(h[0],r.x)+mul(h[3],r.y)-mul(h[2],r.z);
    d[2]= mul(h[0],r.y)+mul(h[1],r.z)-mul(h[3],r.x);
    d[3]= mul(h[0],r.z)+mul(h[2],r.x)-mul(h[1],r.y);
    for(i=0;i<4;i++) {
        turn[i]+=d[i]>>1;
        h[i]=(I)((turn[i]+32768)>>16);
        n+=mul(h[i],h[i]);
    }
    n=((L)268435456-n)>>13;
    for(i=0;i<4;i++) turn[i]+=mul(h[i],(I)n);
}
/* Speed the air takes away in a tick. */
static I drag(I speed,I spread)
{
    I n=mul(air[ab(speed)>>9],spread)>>8;
    return speed<0?-n:n;
}
/* Lowest corner below the pelvis, 1/4096 m. */
static I lowest(const Pose *p,V up)
{
    I low=32767;
    int i;
    for(i=BOX_COUNT-1;i>=0;i--) {
        const SbBox *b=&p->box[i];
        I c=dot(up,b->center);
        if(c-size_of[i]>=low) continue;
        c-=radius(b,half[i],up);
        if(c<low) low=c;
    }
    return low;
}

/* Signed T/I with both scaled to a 16-bit divide. */
static I ratio(L t,L i)
{
    while(i>32767) { i>>=1; t>>=1; }
    if(i<1) i=1;
    if((lab(t)>>15)>=i) return t<0?-32767:32767;
    return quot(t,(I)i);
}
/* Weight as the limbs feel it, root frame, Q16 per tick squared. It
 * only loads a joint while something pushes back: in free flight every
 * part falls together. */
static V weight(const sb_box_motion *m,const V *row,fx gravity)
{
    L x=0,y=0,z=0;
    int i;
    for(i=0;i<m->contacts;i++) {
        x+=m->contact[i].push[0]; y+=m->contact[i].push[1]; z+=m->contact[i].push[2];
    }
    /* Cap a hard landing at four times body weight. */
    while(y> -4*gravity && y>0) { x>>=1; y>>=1; z>>=1; }
    return local(row,v(-x,-y,-z));
}
/* Torque from the weight of everything below joint k, and the inertia
 * to turn it. What the floor adds is up to the contact solver. */
static void strain(const Pose *p,V pull,int k,L *torque,L *inertia)
{
    V a=p->axis[k], o=p->pivot[k], g=cross(pull,a);
    uint16_t below=parts[k];
    L t=0, n=0;
    int i;
    for(i=0;below;i++,below>>=1) if(below&1) {
        V r=sub(p->box[i].center,o), s;
        I d;
        r=v(r.x>>2,r.y>>2,r.z>>2);
        s=v(mul(r.x,mass[i]),mul(r.y,mass[i]),mul(r.z,mass[i]));
        t+=wide(s,g);
        d=dot(a,r);
        n+=wide(s,r)-mul(mul(d,mass[i]),d)+own[i];
    }
    *torque=t*4;
    *inertia=(n>>4)+(n>>7);   /* to angle units per tick squared */
}

/* A crouch cannot outrun the fall: while both hips and knees fold on
 * the floor they speed up no faster than the body comes down, or they
 * would pluck the feet into the air. In flight a tuck is free. */
static int crouching(const sb_body *b,const sb_box_motion *m)
{
    return m->gap<M(30) && m->vel[1]<100 &&
        b->joints[SB_J_R_HIP].state==SB_CONTRACT && b->joints[SB_J_L_HIP].state==SB_CONTRACT &&
        b->joints[SB_J_R_KNEE].state==SB_CONTRACT && b->joints[SB_J_L_KNEE].state==SB_CONTRACT;
}
/* Box corner from the pelvis, root frame. Bits of k pick the sides. */
static V corner(const Pose *p,int box,int k)
{
    const V *r=p->box[box].r.axis;
    V h=half[box];
    I x=k&1?h.x:-h.x, y=k&2?h.y:-h.y, z=k&4?h.z:-h.z;
#define AT(c) q(mul(r[0].c,x)+mul(r[1].c,y)+mul(r[2].c,z))
    return add(p->box[box].center,v(AT(x),AT(y),AT(z)));
#undef AT
}
/* A limp limb already on the floor rests there. Its weight cannot
 * press it on down, or it would lift the body like a jack. */
static int resting(const Pose *p,const sb_box_motion *m,V up,int k,I speed)
{
    int i;
    for(i=0;i<m->contacts;i++) {
        const sb_box_contact *c=&m->contact[i];
        L sink;
        if(!(parts[k] & (1u<<c->box))) continue;
        sink=wide(up,cross(p->axis[k],sub(corner(p,c->box,c->corner),p->pivot[k])));
        if(speed<0) sink=-sink;
        if(sink<0) return 1;
    }
    return 0;
}
static I goal(int j,int state)
{
    int up=state==SB_CONTRACT;
    if(j==SB_J_R_GLUTE || j==SB_J_L_GLUTE) up=!up;
    return (up?range[j].max:range[j].min)*BOX_DEG;
}
/* Next speed of a driven or held joint, limited by its torque. Gravity
 * helps or hinders. spent is the share of the torque used, Q8. */
static I motor(int power10,int j,int state,I angle,I speed,L torque,L inertia,I *spent)
{
    I cap=range[j].rate*BOX_DEG;
    /* Keep the verified 1x and 2x speed caps. Above 2x only
     * increase torque so a single step cannot skip joint contacts. */
    if(power10>10) cap+=mul(cap,power10<20?power10-10:10)/40;
    I want=state==SB_HOLD?0:clamp(goal(j,state)-angle,-cap,cap);
    I gap=want-speed, most;
    L power, net;
    /* Scale torque before converting to the solver fixed point. */
    power=(mul(range[j].torque,1065)*power10/10)*128;
    if(state==SB_HOLD) power*=2;
    net=power+(gap<0?-torque:torque);
    if(net<power>>3) net=power>>3;
    most=ratio(net,inertia);
    if(most<1) most=1;
    gap=clamp(gap,-most,most);
    *spent=quot((L)gap*256,most);
    return speed+gap;
}

/* One floor corner in the solver, in world axes about the mass centre.
 * For each axis: turn per unit push, effective mass, speed to cancel
 * and push so far, plus how far the yielding joints give way. */
#define LIMP 5
typedef struct { V j; I firm, eff, bias, hit, arm[LIMP], gain[LIMP]; } Axis;
typedef struct { V r, was; Axis axis[3]; uint8_t joint[LIMP], limp, box, corner; } Row;
static Row rows[BOX_CONTACTS];
static I give[SB_JOINT_COUNT], least[SB_JOINT_COUNT], most[SB_JOINT_COUNT];
static L heft[SB_JOINT_COUNT];   /* inertia below each yielding joint, 0 if firm */
static L slack[SB_JOINT_COUNT];  /* give before its stops */
static I spent[SB_JOINT_COUNT];
typedef struct { V at, was; I gap; uint8_t box, corner; } Corner;
static Corner corners[BOX_CONTACTS];

/* A push along a world axis turns the body about the other two, p up
 * one and s down the other. */
static void lever(Axis *x,const V *w,int up,I p,int down,I s)
{
    const I *j=&x->j.x;
    V a=w[up], b=w[down];
    x->j=v(sat((mul(a.x,p)-mul(b.x,s))>>10),sat((mul(a.y,p)-mul(b.y,s))>>10),
           sat((mul(a.z,p)-mul(b.z,s))>>10));
    x->firm=clamp(256+((mul(j[up],p)-mul(j[down],s))>>14),256,32767);
    x->eff=quot(4194304L,x->firm);
    x->hit=0;
}
/* Corners that would reach the floor this tick, thinned to the deepest
 * and the outermost in seven directions. A standing or lying body only
 * needs the outline of its support to carry weight, tip or slide. */
static int touch(const Pose *a,const Pose *b,const V *row,fx y,const sb_box_motion *m,V rate)
{
    V up=row[1], from=world(row,a->com), to=world(row,b->com), w[3];
    I high=clamp(((y+m->vel[1])>>4)+from.y,-32767,32767);   /* mass centre after the tick */
    I sweep=clamp(24+((lab(rate.x)+lab(rate.y)+lab(rate.z))>>4),0,M(1024));
    I best[BOX_CONTACTS];
    int i,j,k,count=0;
    for(k=0;k<BOX_CONTACTS;k++) best[k]=-32767;
    for(i=BOX_COUNT-1;i>=0;i--) {
        const SbBox *s=&b->box[i], *o=&a->box[i];
        const I *h=&half[i].x;
        V c, d, e[3], f[3];
        int face=0;
        I low=high-to.y+dot(up,s->center);
        if(low>(L)sweep+size_of[i]) continue;
        for(k=0;k<3;k++) {
            e[k]=world(row,scale(s->r.axis[k],h[k]));
            low-=ab(e[k].y);
        }
        if(low>sweep) continue;
        for(k=0;k<3;k++) f[k]=world(row,scale(o->r.axis[k],h[k]));
        for(k=1;k<3;k++)    /* the face that looks down most */
            if(mul(ab(e[k].y),h[face])>mul(ab(e[face].y),h[k])) face=k;
        c=sub(world(row,s->center),to); d=world(row,o->center);
        for(k=0;k<8;k++) {
            V r=c, p=d;
            I x[BOX_CONTACTS];
            L gap;
            if(((k>>face)&1)!=(e[face].y<0)) continue;
            for(j=0;j<3;j++)
                if(k&(1<<j)) { r=add(r,e[j]); p=add(p,f[j]); }
                else { r=sub(r,e[j]); p=sub(p,f[j]); }
            /* Height now, plus this tick's fall, limb motion and turn. */
            gap=y+m->vel[1]+((L)r.y+from.y)*16+((mul(rate.z,r.x)-mul(rate.x,r.z))>>12);
            if(gap>24*16) continue;
            x[0]=(r.x+r.z)>>4; x[1]=r.x+r.z; x[2]=r.x-r.z; x[3]=r.z-r.x; x[4]=-r.x-r.z;
            x[5]=r.x+(r.z>>4); x[6]=r.z; x[7]=-r.z;
            low=clamp(gap>>3,-8192,8192);
            for(j=0;j<BOX_CONTACTS;j++) {
                Corner *t=&corners[j];
                I n=x[j]-low;
                if(n<=best[j]) continue;
                best[j]=n;
                t->at=r; t->was=p; t->box=i; t->corner=k;
            }
        }
    }
    if(best[0]==-32767) return 0;
    {   /* inverse inertia in world axes */
        const I *t=b->inverse;
        V f[3];
        for(k=0;k<3;k++) {
            V u=row[k];
            f[k]=v(q(row3(t[0],t[3],t[4],u)),q(row3(t[3],t[1],t[5],u)),q(row3(t[4],t[5],t[2],u)));
        }
        for(k=0;k<3;k++) w[k]=v(dot(row[k],f[0]),dot(row[k],f[1]),dot(row[k],f[2]));
    }
    for(k=0;k<BOX_CONTACTS;k++) {
        const Corner *t=&corners[k];
        Row *o=&rows[count];
        V n=t->at, d;
        L gap;
        for(j=0;j<count && (rows[j].box!=t->box || rows[j].corner!=t->corner);j++) ;
        if(j<count) continue;
        o->box=t->box; o->corner=t->corner; o->limp=0;
        o->r=n; o->was=t->was;
        d=sub(n,sub(t->was,from));
        gap=y+(L)t->was.y*16;
        if(gap<0) gap=0;
        o->axis[0].bias=sat((L)d.x*16);
        o->axis[1].bias=sat((L)d.y*16+gap);
        o->axis[2].bias=sat((L)d.z*16);
        lever(&o->axis[0],w,1,n.z,2,n.y);
        lever(&o->axis[1],w,2,n.x,0,n.z);
        lever(&o->axis[2],w,0,n.y,1,n.x);
        count++;
    }
    return count;
}
/* Let the yielding joints above each corner give way to its push. */
static void soften(int count,const Pose *p,const V *row)
{
    int i,j,k;
    for(i=0;i<count;i++) {
        Row *o=&rows[i];
        V at, way[LIMP];
        o->limp=0;
        for(k=0;k<SB_JOINT_COUNT && o->limp<LIMP;k++)
            if(heft[k] && (parts[k] & (1u<<o->box))) {
                if(!o->limp) at=corner(p,o->box,o->corner);
                way[o->limp]=world(row,cross(p->axis[k],sub(at,p->pivot[k])));
                o->joint[o->limp++]=k;
            }
        if(o->limp) for(j=0;j<3;j++) {
            Axis *x=&o->axis[j];
            L e=x->firm;
            for(k=0;k<o->limp;k++) {
                I arm=j==0?way[k].x:j==1?way[k].y:way[k].z;
                /* Corner speed per joint speed, and back. */
                x->arm[k]=arm+(arm>>3);
                x->gain[k]=ratio((L)arm*32768,heft[o->joint[k]]);
                e+=mul(x->arm[k],x->gain[k])>>8;
            }
            x->eff=quot(4194304L,clamp(e,256,32767));
        }
    }
}
static void hit(Row *o,int k,I d,I *vel,V *rate)
{
    Axis *x=&o->axis[k];
    int i;
    x->hit+=d;
    vel[k]=sat((L)vel[k]+d);
    rate->x=sat(rate->x+(mul(x->j.x,d)>>10));
    rate->y=sat(rate->y+(mul(x->j.y,d)>>10));
    rate->z=sat(rate->z+(mul(x->j.z,d)>>10));
    for(i=0;i<o->limp;i++) {
        int u=o->joint[i];
        slack[u]+=mul(x->gain[i],d)>>8;
        give[u]=clamp(slack[u],least[u],most[u]);
    }
}
/* Change in push that would stop corner o along axis k right now. */
static inline __attribute__((always_inline)) I needed(const Row *o,int k,const I *vel,const V *w)
{
    const Axis *x=&o->axis[k];
    V r=o->r;
    L u=k==0 ? mul(w->y,r.z)-mul(w->z,r.y) :
        k==1 ? mul(w->z,r.x)-mul(w->x,r.z) : mul(w->x,r.y)-mul(w->y,r.x);
    I most=o->axis[1].hit;
    int n;
    u=(u>>12)+vel[k]+x->bias;
    for(n=0;n<o->limp;n++) u+=mul(give[o->joint[n]],x->arm[n])>>8;
    u=x->hit-(mul(sat(u),x->eff)>>14);
    if(k==1) return clamp(u,0,32767)-x->hit;
    return clamp(u,-most,most)-x->hit;
}
/* Pushes that stop each corner at the floor and keep it from sliding.
 * Friction holds up to the corner's own normal push (mu = 1). After a
 * new touch the first passes answer all corners together, so two feet
 * share a load evenly. The rest settle one corner at a time. */
static void push(int count,int fresh,I *vel,V *rate)
{
    I all[BOX_CONTACTS];
    int pass,i;
    if(fresh && count>1) for(pass=0;pass<2;pass++) {
#define TOGETHER(k) \
        for(i=0;i<count;i++) all[i]=needed(&rows[i],k,vel,rate); \
        for(i=0;i<count;i++) if(all[i]) hit(&rows[i],k,all[i]/2,vel,rate);
        TOGETHER(1) TOGETHER(0) TOGETHER(2)
#undef TOGETHER
    }
    for(pass=0;pass<6;pass++) {
        I change=0, load=0;
        for(i=0;i<count;i++) {
            Row *o=&rows[pass&1?count-1-i:i];
            I d=needed(o,1,vel,rate), n;
#define APPLY(k) if(d) { hit(o,k,d,vel,rate); d=ab(d); if(d>change) change=d; }
            APPLY(1)
            n=o->axis[1].hit;
            if(!n && !o->axis[0].hit && !o->axis[2].hit) continue;
            d=needed(o,0,vel,rate); APPLY(0)
            d=needed(o,2,vel,rate); APPLY(2)
#undef APPLY
            if(n>load) load=n;
        }
        if(change<=2+(load>>5)) break;
    }
}
/* Joints that cannot hold against the floor with the torque they have
 * left give way. A leg driven into the ground then lifts the body as
 * fast as it is strong, and a hard landing folds the knees. All pushes
 * drop to what the weakest joint bears before the joints are freed. */
static int overload(const sb_body *b,const sb_box_motion *m,const Pose *p,const V *row,
                    int count,I *vel,V *rate)
{
    static L used[SB_JOINT_COUNT], load[SB_JOINT_COUNT];
    uint16_t boxes=0;
    uint32_t over=0;
    V f[BOX_CONTACTS], at[BOX_CONTACTS];
    I bear=256;
    int i,j,k;
    for(i=0;i<count;i++) {
        const Axis *x=rows[i].axis;
        if(!x[1].hit) continue;
        boxes|=1u<<rows[i].box;
        f[i]=local(row,v(x[0].hit>>2,x[1].hit>>2,x[2].hit>>2));
        at[i]=corner(p,rows[i].box,rows[i].corner);
    }
    if(!boxes) return 0;
    /* Torques here are 1/512 of those from strain(). */
#define LIMIT(k) mul(b->joints[k].state==SB_HOLD?range[k].torque*2:range[k].torque,266)*m->power10/10
    for(k=0;k<SB_JOINT_COUNT;k++) {
        L limit, need, t=0;
        V a, g;
        if(b->joints[k].state==SB_RELAX || m->jam[k]>1 || !(parts[k]&boxes)) continue;
        a=p->axis[k];
        for(i=0;i<count;i++) if(rows[i].axis[1].hit && (parts[k]&(1u<<rows[i].box))) {
            g=sub(at[i],p->pivot[k]);
            t+=wide(v(g.x>>2,g.y>>2,g.z>>2),cross(f[i],a))*4;
        }
        limit=LIMIT(k);
        /* 5x HOLD can exceed the old 16-bit intermediate. */
        used[k]=((limit>>4)*spent[k])>>4;
        load[k]=t;
        need=used[k]-t;
        if(lab(need)<=limit) continue;
        over|=1UL<<k;
        limit=need<0?limit+used[k]:limit-used[k];
        i=ratio(limit*256,lab(t)|1);
        if(i<bear) bear=i<0?0:i;
    }
    if(!over) return 0;
    for(i=0;i<count;i++) for(j=2;j>=0;j--) {
        I d=rows[i].axis[j].hit;
        d=(I)(mul(d,bear)>>8)-d;
        if(d) hit(&rows[i],j,d,vel,rate);
    }
    for(k=0;k<SB_JOINT_COUNT;k++) if(over>>k&1) {
        L limit=LIMIT(k), torque, need=used[k]-(load[k]>>8)*bear;
        if(used[k]<load[k]) { need+=limit; least[k]=0; }
        else { need-=limit; most[k]=0; }
        strain(p,v(0,0,0),k,&torque,&heft[k]);
        slack[k]=-ratio(need*16,heft[k]>>5);
        give[k]=clamp(slack[k],least[k],most[k]);
    }
#undef LIMIT
    return 1;
}

static void publish(sb_body *b,const Pose *p,const V *row,fx x,fx y,fx z)
{
    int i;
    for(i=0;i<SB_POINT_COUNT;i++) {
        sb_point *s=&b->points[i];
        V w=world(row,p->pt[i]);
        s->px=s->x; s->py=s->y; s->pz=s->z;
        s->x=x+(fx)w.x*16;
        s->y=y+(fx)w.y*16;
        s->z=z+(fx)w.z*16;
        s->contact=0;
    }
}
static void mark_contacts(sb_body *b,const sb_box_motion *m)
{
    static const uint8_t point[BOX_COUNT]={
        SB_PELVIS,SB_LUMBAR,SB_CHEST,SB_HEAD,
        SB_R_ELBOW,SB_R_WRIST,SB_R_HAND, SB_L_ELBOW,SB_L_WRIST,SB_L_HAND,
        SB_R_KNEE,SB_R_ANKLE,SB_R_FOOT, SB_L_KNEE,SB_L_ANKLE,SB_L_FOOT
    };
    int i;
    for(i=0;i<m->contacts;i++) b->points[point[m->contact[i].box]].contact=1;
}
static void freeze(sb_body *b)
{
    int i;
    for(i=0;i<SB_POINT_COUNT;i++) {
        sb_point *p=&b->points[i];
        p->px=p->x; p->py=p->y; p->pz=p->z;
    }
}
/* Motion holds the complete dynamic state. Recreate the display
 * landmarks and joint commands at an exact turn boundary. */
/* Drop the pose cache. It is exact, so results never depend on it: timing
 * runs start from it empty, and an abandoned background step may have left
 * an entry half built. */
void sb_boxes_forget(void) { pool[0].valid=pool[1].valid=pool[2].valid=0; keep=0; }
/* Called on entry to the API below; main.c uses it to abandon a background
 * step that is paused part way, since the pose cache and the step scratch
 * above are shared. */
void (*sb_boxes_guard)(void);
#define GUARD() do { if(sb_boxes_guard) sb_boxes_guard(); } while(0)
void sb_boxes_restore(sb_body *b,const sb_box_motion *m,fx x,fx y,fx z)
{
    GUARD();
    int i;
    V row[3];
    orient(m->turn,row);
    publish(b,fit(m->angle),row,x,y,z);
    mark_contacts(b,m);
    freeze(b);
    for(i=0;i<SB_JOINT_COUNT;i++) b->joints[i].state=m->last[i];
}

void sb_boxes_init(sb_body *b,sb_box_motion *m)
{
    GUARD();
    static const sb_box_motion zero;
    V row[3];
    Pose *p;
    int i;
    sb_body_init(b);
    *m=zero;
    m->power10=10;
    m->turn[0]=1L<<30;
    for(i=0;i<SB_JOINT_COUNT;i++) {
        m->angle[i]=range[i].guard*BOX_DEG;
        m->last[i]=SB_HOLD;
    }
    m->supported=1;
    p=fit(m->angle);
    orient(m->turn,row);
    publish(b,p,row,-FX_MILLI(31),-(fx)lowest(p,row[1])*16,0);
    /* One held tick finds what each foot carries. It moves nothing. */
    sb_boxes_step(b,m);
    b->step_count=0;
    m->quiet=0;
}

/* Left and right alike in pose, motion and orders. The exact outcome
 * is then alike too, only rounding would pick a side and grow from
 * there. A limp body is left to flop to one side, as a real one does. */
#define MIRROR(k) for(k=SB_J_R_PEC;k<SB_JOINT_COUNT;k=k==SB_J_R_WRIST?SB_J_R_GLUTE:k==SB_J_R_ANKLE?SB_JOINT_COUNT:k+1)
static int mirrored(const sb_body *b,const sb_box_motion *m)
{
    int k;
    if(m->turn[1] || m->turn[2] || m->vel[2] || m->spin[0] || m->spin[1]) return 0;
    for(k=0;k<SB_JOINT_COUNT;k++) if(b->joints[k].state==SB_RELAX) return 0;
    MIRROR(k) if(b->joints[k].state!=b->joints[k+4].state ||
                 m->angle[k]!=m->angle[k+4] || m->speed[k]!=m->speed[k+4]) return 0;
    return 1;
}
static int even_out(sb_box_motion *m,const I *old)
{
    int k, any=0;
    MIRROR(k) {
        I a=m->angle[k], c=m->angle[k+4];
        if(a==c) continue;
        a=((L)a+c)/2;
        m->angle[k]=m->angle[k+4]=a;
        m->speed[k]=m->speed[k+4]=a-old[k];
        any=1;
    }
    return any;
}

void sb_boxes_step(sb_body *b,sb_box_motion *m)
{
    GUARD();
    int i,j,moved=0,active=0,count,crouch,fresh=0,even;
    I old[SB_JOINT_COUNT], low;
    L torque, inertia;
    const sb_point *root=&b->points[SB_PELVIS];
    fx x=root->x,y=root->y,z=root->z;
    V row[3], to[3], spin, rate, flow={0,0,0}, from, pull;
    Pose *a, *n, *guess;
    m->events=0;
    if(m->gap>100) m->lifted=1;
    for(i=0;i<SB_JOINT_COUNT;i++) {
        int state=b->joints[i].state;
        if(m->last[i]!=state) {
            m->blocked&=~((uint32_t)1<<i);
            m->last[i]=(uint8_t)state; m->jam[i]=0;
            m->quiet=0; m->asleep=0;
        }
    }
    b->step_count++;
    if(m->asleep && y==m->rest_y) return;
    m->asleep=0;
    keep=a=fit(m->angle);
    orient(m->turn,row);
    weigh(a);
    pull=weight(m,row,b->gravity_step);
    crouch=crouching(b,m);
    even=mirrored(b,m);
    for(i=0;i<SB_JOINT_COUNT;i++) {
        int state=b->joints[i].state;
        I speed=m->speed[i], at=old[i]=m->angle[i];
        heft[i]=slack[i]=0; spent[i]=give[i]=0;
        least[i]=range[i].min*BOX_DEG-at;
        most[i]=range[i].max*BOX_DEG-at;
        if(state==SB_HOLD && !speed) continue;
        if(state!=SB_HOLD && state!=SB_RELAX && at==goal(i,state)) { m->speed[i]=0; continue; }
        strain(a,pull,i,&torque,&inertia);
        if(state==SB_RELAX) {
            /* Passive tissue damps a limp joint, more once it lies. */
            I ease=m->supported && y<FX_MILLI(300) ? 9 : 15;
            I sag=clamp(ratio(torque,inertia),-48,48);
            if(sag && resting(a,m,row[1],i,sag)) sag=0;
            speed=clamp(mul(speed,ease)/16+sag,-320,320);
            /* Folded against its own body it carries load after all. */
            if(!m->jam[i]) heft[i]=inertia;
        } else if(m->jam[i]>1) {
            /* Pressed against the body: try again in a moment. */
            m->jam[i]--; m->speed[i]=0; continue;
        } else {
            I slow=speed+(i==SB_J_R_KNEE || i==SB_J_L_KNEE ? 40 : 20);
            speed=motor(m->power10,i,state,at,speed,torque,inertia,&spent[i]);
            if(crouch && speed>slow && (parts[i] & 0xfc00)) speed=slow;
        }
        m->angle[i]=clamp(at+speed,range[i].min*BOX_DEG,range[i].max*BOX_DEG);
        m->speed[i]=m->angle[i]-at;
        least[i]=range[i].min*BOX_DEG-m->angle[i];
        most[i]=range[i].max*BOX_DEG-m->angle[i];
    }
    if(sb_substep_hook) sb_substep_hook();
    n=fit(m->angle);
    weigh(n);
    /* Same momentum, new shape: the trunk turns at whatever rate is
     * left after the limbs have taken their part. */
    spin=local(row,v(m->spin[0],m->spin[1],m->spin[2]));
    if(n!=a) flow=internal(a,n);
    guess=n;
    rate=world(row,turning(n,sub(spin,flow)));
    m->vel[1]=sat((L)m->vel[1]+b->gravity_step);
    count=touch(a,n,row,y,m,rate);
    for(i=0;i<SB_JOINT_COUNT && !heft[i];i++) ;
    if(i<SB_JOINT_COUNT) soften(count,n,row);
    for(i=0;i<count;i++) {
        /* Start from the last tick's pushes, they barely change. */
        const sb_box_contact *c=m->contact;
        for(j=0;j<m->contacts && (c->box!=rows[i].box || c->corner!=rows[i].corner);j++) c++;
        if(j==m->contacts) { fresh=1; continue; }
        hit(&rows[i],1,c->push[1],m->vel,&rate);
        hit(&rows[i],0,c->push[0],m->vel,&rate);
        hit(&rows[i],2,c->push[2],m->vel,&rate);
    }
    push(count,fresh,m->vel,&rate);
    if(overload(b,m,n,row,count,m->vel,&rate)) {
        soften(count,n,row);
        push(count,1,m->vel,&rate);
    }
    for(i=0;i<SB_JOINT_COUNT;i++) if(heft[i]) {
        m->angle[i]+=give[i]; m->speed[i]+=give[i];
    }
    if(even) even_out(m,old);
    for(i=0;i<SB_JOINT_COUNT;i++) least[i]=m->angle[i];
    n=resolve(m,old);
    if(even && even_out(m,old)) n=fit(m->angle);
    for(i=0;i<SB_JOINT_COUNT;i++)
        if(least[i]!=m->angle[i]) m->jam[i]=m->speed[i]?1:4;
        else if(m->jam[i]==1) m->jam[i]=0;
    /* The jam retry counter cycles while blocked. Latch until real
     * travel resumes or the player changes this joint's command. */
    for(i=0;i<SB_JOINT_COUNT;i++) {
        uint32_t bit=(uint32_t)1<<i;
        if(m->speed[i]) m->blocked&=~bit;
        else if(m->jam[i] && b->joints[i].state>=SB_CONTRACT && !(m->blocked&bit)) {
            m->blocked|=bit;
            m->events|=SB_BLOCK;
        }
    }
    if(n!=guess) { weigh(n); flow=internal(a,n); }
    for(i=0;i<SB_JOINT_COUNT;i++) {
        if(!m->speed[i]) continue;
        moved=1;
        if(b->joints[i].state!=SB_RELAX) active=1;
        /* A limp joint may fold at once, but keeps no more than a swing. */
        else m->speed[i]=clamp(m->speed[i],-320,320);
    }
    m->contacts=0;
    m->supported=0;
    {
        L u=m->spin[0], w=m->spin[1], q=m->spin[2];
        for(i=0;i<count;i++) {
            sb_box_contact *c=&m->contact[m->contacts];
            Row *o=&rows[i];
            V f=v(o->axis[0].hit,o->axis[1].hit,o->axis[2].hit), e=o->r;
            if(!f.y) continue;
            u+=(mul(e.y,f.z)-mul(e.z,f.y))>>10;
            w+=(mul(e.z,f.x)-mul(e.x,f.z))>>10;
            q+=(mul(e.x,f.y)-mul(e.y,f.x))>>10;
            c->push[0]=f.x; c->push[1]=f.y; c->push[2]=f.z;
            c->box=o->box; c->corner=o->corner;
            m->contacts++;
            m->supported=1;
        }
        m->spin[0]=sat(u); m->spin[1]=sat(w); m->spin[2]=sat(q);
    }
    if(even) m->vel[2]=m->spin[0]=m->spin[1]=0;
    if(m->supported && m->lifted) {
        m->events|=SB_LAND;
        m->lifted=0;
    }
    if(!m->supported) {
        /* Air slows the whole figure, not one part turning on another. */
        for(i=0;i<3;i++) {
            m->vel[i]-=drag(m->vel[i],n->spread);
            m->spin[i]-=drag(sat(mul(m->spin[i],3)),n->spread)/4;
        }
    }
    spin=local(row,v(m->spin[0],m->spin[1],m->spin[2]));
    rate=world(row,turning(n,sub(spin,flow)));
    if(even) rate.x=rate.y=0;
    /* A still figure whose mass centre is over its support stays put
     * instead of creeping on rounding. */
    if(m->supported && !moved && y+(fx)lowest(n,row[1])*16<64 &&
       lab(m->vel[0])+lab(m->vel[1])+lab(m->vel[2])<96 &&
       lab(rate.x)+lab(rate.y)+lab(rate.z)<160) {
        I e[8]={-32767,-32767,-32767,-32767,-32767,-32767,-32767,-32767};
        for(i=0;i<count;i++) {
            I u=rows[i].r.x, w=rows[i].r.z;
            I d[8]={u,-u,w,-w,u+w,u-w,w-u,-u-w};
            if(rows[i].axis[1].hit) for(j=0;j<8;j++) if(d[j]>e[j]) e[j]=d[j];
        }
        for(j=0;j<8 && e[j]>16;j++) ;
        if(j==8) {
            for(i=0;i<3;i++) m->vel[i]=m->spin[i]=0;
            freeze(b);
            m->asleep=1; m->rest_y=y; m->quiet=0;
            return;
        }
    }
    if(rate.x || rate.y || rate.z) spin_by(m->turn,rate);
    orient(m->turn,to);
    /* Free translation is at the mass centre, not at the pelvis. */
    from=sub(world(row,a->com),world(to,n->com));
    x+=m->vel[0]+(fx)from.x*16;
    y+=m->vel[1]+(fx)from.y*16;
    z+=m->vel[2]+(fx)from.z*16;
    low=lowest(n,to[1]);
    if(m->supported || y+(fx)low*16<0) {
        /* Take out the curvature error of the step: the loaded corners
         * stay on the floor and, unless they slipped, on their spot. */
        L dx=0,dz=0;
        int grip=0;
        dx=-(fx)low*16-y;
        y+=dx;
        /* What the floor took out of the fall is gone for good. */
        if(dx>0 && m->vel[1]<0) m->vel[1]=m->vel[1]+dx>0?0:(I)(m->vel[1]+dx);
        dx=0;
        for(i=0;i<count;i++) {
            const Row *o=&rows[i];
            V w;
            I most=o->axis[1].hit;
            if(!most || ab(o->axis[0].hit)>=most || ab(o->axis[2].hit)>=most) continue;
            w=sub(o->was,world(to,corner(n,o->box,o->corner)));
            dx+=root->x-x+(fx)w.x*16;
            dz+=root->z-z+(fx)w.z*16;
            grip++;
        }
        if(grip) {
            x+=clamp(dx/grip,-1024,1024);
            if(!even) z+=clamp(dz/grip,-1024,1024);
        }
    }
    m->gap=clamp((y>>4)+low,0,32767);
    publish(b,n,to,x,y,z);
    mark_contacts(b,m);
    /* A pile can rock between contact corners indefinitely. Sleep once
     * the mass centre has kept its height for half a second, on the
     * floor and with no motor advancing. */
    if(!active && y+(fx)low*16<=FX_MILLI(14)) {
        fx height=y+(fx)dot(to[1],n->com)*16;
        if(!m->quiet || lab(height-m->rest_y)>FX_MILLI(7)) {
            m->rest_y=height; m->quiet=0;
        }
        if(++m->quiet>=32 && m->supported) {
            m->asleep=1; m->rest_y=y; m->quiet=0;
            for(i=0;i<SB_JOINT_COUNT;i++) m->speed[i]=0;
            for(i=0;i<3;i++) m->vel[i]=m->spin[i]=0;
            freeze(b);
        }
    } else m->quiet=0;
}

/* Joint angle at preview frames 1..3 (motor steps 2, 3 and 5) and the
 * body orientation. Returns 0 when the joint would not move. */
static int preview_angles(const sb_body *b,const sb_box_motion *m,int j,
                          I shown[3],V row[3])
{
    static const uint8_t at[3]={2,3,5};
    I angle, speed, used;
    L torque, inertia;
    int i,f,state;
    if(j<0 || j>=SB_JOINT_COUNT) return 0;
    state=b->joints[j].state;
    if(state!=SB_CONTRACT && state!=SB_EXTEND) return 0;
    angle=m->angle[j];
    orient(m->turn,row);
    strain(fit(m->angle),weight(m,row,b->gravity_step),j,&torque,&inertia);
    speed=m->speed[j];
    for(i=0;i<5;i++) {
        speed=motor(m->power10,j,state,angle,speed,torque,inertia,&used);
        angle=clamp(angle+speed,range[j].min*BOX_DEG,range[j].max*BOX_DEG);
        for(f=0;f<3;f++) if(at[f]==i+1) shown[f]=angle;
    }
    return angle!=m->angle[j];
}
static void preview_pose_out(const sb_body *b,const sb_box_motion *m,int j,
                             I shown,const V row[3],int16_t out[][3])
{
    I angle[SB_JOINT_COUNT];
    const Pose *p;
    const sb_point *root=&b->points[SB_PELVIS];
    int i;
    for(i=0;i<SB_JOINT_COUNT;i++) angle[i]=m->angle[i];
    angle[j]=shown;
    p=fit(angle);
    for(i=0;i<SB_POINT_COUNT;i++) {
        V w=world(row,p->pt[i]);
        fx x=root->x+(fx)w.x*16;
        fx y=root->y+(fx)w.y*16;
        fx z=root->z+(fx)w.z*16;
        out[i][0]=(int16_t)(x>>8);
        out[i][1]=(int16_t)(y>>8);
        out[i][2]=(int16_t)(z>>8);
    }
}
int sb_boxes_preview_frames(const sb_body *b,const sb_box_motion *m,int j,
                            int16_t out[][SB_POINT_COUNT][3])
{
    GUARD();
    I shown[3];
    V row[3];
    int f;
    if(!preview_angles(b,m,j,shown,row)) return 0;
    for(f=0;f<3;f++) preview_pose_out(b,m,j,shown[f],row,out[f]);
    return 1;
}
int sb_boxes_preview_frame(const sb_body *b,const sb_box_motion *m,int j,
                           int f,int16_t out[][3])
{
    GUARD();
    I shown[3];
    V row[3];
    if(f<0 || f>2 || !preview_angles(b,m,j,shown,row)) return 0;
    preview_pose_out(b,m,j,shown[f],row,out);
    return 1;
}
int sb_boxes_preview(const sb_body *b,const sb_box_motion *m,int j,fx out[][3])
{
    int16_t frames[3][SB_POINT_COUNT][3];
    int i;
    if(!sb_boxes_preview_frames(b,m,j,frames)) return 0;
    for(i=0;i<SB_POINT_COUNT;i++) {
        out[i][0]=(fx)frames[2][i][0]*256;
        out[i][1]=(fx)frames[2][i][1]*256;
        out[i][2]=(fx)frames[2][i][2]*256;
    }
    return 1;
}
void sb_boxes_forecast_step(const sb_body *source, const sb_box_motion *motion,
                            sb_body *copy, sb_box_motion *state, fx centers[][3],
                            uint16_t step)
{
    if (!step) {
        *copy = *source;
        *state = *motion;
        sb_boxes_com(source, motion, centers[0]);
    }
    sb_boxes_step(copy, state);
    sb_boxes_com(copy, state, centers[step+1]);
}
void sb_boxes_hit(sb_body *b,sb_box_motion *m,int box,const fx at[3],const int16_t push[3])
{
    GUARD();
    const sb_point *root=&b->points[SB_PELVIS];
    const Pose *p=fit(m->angle);
    V row[3], f=v(push[0],push[1],push[2]), r, w;
    int k;
    orient(m->turn,row);
    r=v(sat((at[0]-root->x)>>4),sat((at[1]-root->y)>>4),sat((at[2]-root->z)>>4));
    w=local(row,r);          /* from the pelvis, root frame */
    r=sub(r,world(row,p->com));
    m->vel[0]=sat((L)m->vel[0]+f.x);
    m->vel[1]=sat((L)m->vel[1]+f.y);
    m->vel[2]=sat((L)m->vel[2]+f.z);
    m->spin[0]=sat(m->spin[0]+((mul(r.y,f.z)-mul(r.z,f.y))>>10));
    m->spin[1]=sat(m->spin[1]+((mul(r.z,f.x)-mul(r.x,f.z))>>10));
    m->spin[2]=sat(m->spin[2]+((mul(r.x,f.y)-mul(r.y,f.x))>>10));
    f=local(row,f);
    for(k=0;k<SB_JOINT_COUNT;k++) if(parts[k]&(1u<<box)) {
        L torque, inertia, t;
        strain(p,v(0,0,0),k,&torque,&inertia);
        /* Lever arm Q12 times push Q16, as gain and hit() above. */
        t=wide(cross(p->axis[k],sub(w,p->pivot[k])),f);
        t=t>16000000L?16000000L:t<-16000000L?-16000000L:t;
        m->speed[k]=clamp((L)m->speed[k]+ratio(t*128,inertia),-640,640);
    }
    m->asleep=0; m->quiet=0;
}
int16_t sb_boxes_sin(int16_t a)
{
    if(a>180*BOX_DEG) a-=360*BOX_DEG;
    if(a<-180*BOX_DEG) a+=360*BOX_DEG;
    return sin16(a);
}
void sb_boxes_ease(sb_body *b,sb_box_motion *m,const int16_t angle[SB_JOINT_COUNT],
                   const int16_t turn[4],int left)
{
    GUARD();
    const sb_point *root=&b->points[SB_PELVIS];
    const Pose *p;
    V row[3];
    L n=0, along=0;
    fx x=root->x, z=root->z;
    int i;
    for(i=0;i<SB_JOINT_COUNT;i++) {
        m->speed[i]=left>1?quot(angle[i]-m->angle[i],left):angle[i]-m->angle[i];
        m->angle[i]+=m->speed[i];
    }
    for(i=0;i<4;i++) along+=mul((I)(m->turn[i]>>17),turn[i])>>2;
    for(i=0;i<4;i++) {
        /* Q15 steps on the shorter way round, then back to length one. */
        L to=(L)(along<0?-turn[i]:turn[i])*65536;
        m->turn[i]=left>1?m->turn[i]+(to/left-m->turn[i]/left):to;
    }
    for(i=0;i<2;i++) {
        I h[4]; int k;
        for(n=0,k=0;k<4;k++) { h[k]=(I)((m->turn[k]+32768)>>16); n+=mul(h[k],h[k]); }
        n=((L)268435456-n)>>13;
        for(k=0;k<4;k++) m->turn[k]+=mul(h[k],(I)clamp(n,-32767,32767));
    }
    p=fit(m->angle);
    orient(m->turn,row);
    publish(b,p,row,x,-(fx)lowest(p,row[1])*16,z);
    m->contacts=0; m->asleep=0; m->quiet=0; m->supported=1; m->lifted=0; m->gap=0; m->events=0;
    for(i=0;i<3;i++) m->vel[i]=m->spin[i]=0;
}
fx sb_boxes_bottom(const sb_body *b,const sb_box_motion *m)
{
    GUARD();
    V row[3];
    orient(m->turn,row);
    return b->points[SB_PELVIS].y+(fx)lowest(fit(m->angle),row[1])*16;
}
void sb_boxes_com(const sb_body *b,const sb_box_motion *m,fx out[3])
{
    GUARD();
    const sb_point *root=&b->points[SB_PELVIS];
    V row[3], w;
    orient(m->turn,row);
    w=world(row,fit(m->angle)->com);
    out[0]=root->x+(fx)w.x*16;
    out[1]=root->y+(fx)w.y*16;
    out[2]=root->z+(fx)w.z*16;
}
