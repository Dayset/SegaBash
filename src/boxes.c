/* Articulated cuboids, fixed 60 Hz. Local distances are 1/1024 m,
 * axes Q12. Only the root translation uses 16.16. Every frame is
 * reconstructed from the joint tree: no link stretching, no cumulative
 * matrix drift, no sphere collisions. Scratch is shared by sequential
 * ROM calls, never stored in the replay or allocated on the 68k stack. */
#include "boxes.h"

typedef int16_t I;
typedef int32_t L;
typedef struct { I x,y,z; } V;
typedef struct { V axis[3]; } Basis;
typedef struct { V center, extent; Basis r; } SbBox;
typedef struct { V pivot, axis; uint16_t parts; } Hinge;
typedef struct {
    SbBox box[BOX_COUNT];
    V pt[SB_POINT_COUNT], com;
    Hinge hinge[BOX_DOF];
    I low;
    uint16_t support;
    V contact;
} Pose;
static Pose pose, next;
static const Basis identity = {{{4096,0,0},{0,4096,0},{0,0,4096}}};
static const V half[BOX_COUNT] = {
    {94,78,161}, {76,68,97}, {106,176,174}, {96,108,96},
    {55,85,54}, {47,164,46}, {61,66,57},
    {55,85,54}, {47,164,46}, {61,66,57},
    {68,185,67}, {56,169,54}, {119,56,61},
    {68,185,67}, {56,169,54}, {119,56,61}
};
/* Relative masses, sum 128. */
static const I mass[BOX_COUNT] = {18,10,26,10, 4,3,2,4,3,2, 12,8,3,12,8,3};
typedef struct { I min, max, guard, rate; } Range;
static const Range range[SB_JOINT_COUNT] = {
    {-35,50,0,4}, {-28,110,0,5},
#define ARM { -48,95,12,7 }, {-70,180,19,7}, {0,145,79,8}, {-60,70,10,6}
    ARM, ARM,
#undef ARM
#define LEG {-9,75,1,5}, {-40,120,5,6}, {0,150,11,7}, {-36,40,6,5}
    LEG, LEG
#undef LEG
};
static const I sine[91] = {0,71,143,214,286,357,428,499,570,641,711,782,
    852,921,991,1060,1129,1198,1266,1334,1401,1468,1534,1600,
    1666,1731,1796,1860,1923,1986,2048,2110,2171,2231,2290,2349,
    2408,2465,2522,2578,2633,2687,2741,2793,2845,2896,2946,2996,
    3044,3091,3138,3183,3228,3271,3314,3355,3396,3435,3474,3511,
    3547,3582,3617,3650,3681,3712,3742,3770,3798,3824,3849,3873,
    3896,3917,3937,3956,3974,3991,4006,4021,4034,4046,4056,4065,
    4074,4080,4086,4090,4094,4095,4096};
static inline L mul(I a,I b) { return (L)a*b; }
static inline I q(L a) { return (I)((a+2048)>>12); }
static inline I ab(I a) { return a<0 ? (I)-a : a; }
static inline I clamp(L a,I lo,I hi) { return a<lo?lo:a>hi?hi:(I)a; }
static inline V v(I x,I y,I z) { V a={x,y,z}; return a; }
static inline V add(V a,V b) { return v(a.x+b.x,a.y+b.y,a.z+b.z); }
static inline V sub(V a,V b) { return v(a.x-b.x,a.y-b.y,a.z-b.z); }
static inline V scale(V a,I b) { return v(q(mul(a.x,b)),q(mul(a.y,b)),q(mul(a.z,b))); }
static inline I dot(V a,V b) { return q(mul(a.x,b.x)+mul(a.y,b.y)+mul(a.z,b.z)); }
static V cross(V a,V b) {
    return v(q(mul(a.y,b.z)-mul(a.z,b.y)),q(mul(a.z,b.x)-mul(a.x,b.z)),
             q(mul(a.x,b.y)-mul(a.y,b.x)));
}
static I sin16(I a)
{
    I sign=1, i;
    if(a<0) { a=-a; sign=-1; }
    if(a>=2880) { a-=2880; sign=-sign; }
    if(a>1440) a=2880-a;
    if(a==1440) return sign*4096;
    i=a>>4;
    return sign*(sine[i]+((mul(sine[i+1]-sine[i],a&15)+8)>>4));
}
static void rotate(Basis *r,int axis,I angle)
{
    int i=(axis+1)%3, j=(axis+2)%3;
    V x=r->axis[i], y=r->axis[j];
    I s=sin16(angle), c=sin16(angle+1440);
    r->axis[i]=add(scale(x,c),scale(y,s));
    r->axis[j]=sub(scale(y,c),scale(x,s));
}
static V offset(V o,const Basis *r,I x,I y,I z)
{
    if(x) o=add(o,scale(r->axis[0],x));
    if(y) o=add(o,scale(r->axis[1],y));
    if(z) o=add(o,scale(r->axis[2],z));
    return o;
}
static void hinge(Pose *p,Basis *r,V pivot,int j,int axis,int sign,I angle,uint16_t mask)
{
    Hinge *h=&p->hinge[j];
    h->pivot=pivot; h->parts=mask;
    h->axis=sign>0?r->axis[axis]:sub(v(0,0,0),r->axis[axis]);
    rotate(r,axis,sign*angle);
}
static void place(Pose *p,int id,Basis r,V center)
{
    SbBox *b=&p->box[id];
    V a=r.axis[0], d=r.axis[1], f=r.axis[2], h=half[id];
    b->r=r; b->center=center;
#define EXT(k) q(mul(ab(a.k),h.x)+mul(ab(d.k),h.y)+mul(ab(f.k),h.z))
    b->extent=v(EXT(x),EXT(y),EXT(z));
#undef EXT
    if(center.y-b->extent.y<p->low) p->low=center.y-b->extent.y;
}

static void build(Pose *p,const I *a)
{
    int side,i;
    L x=0,y=0,z=0;
    Basis root=identity, chest, r;
    V o=v(0,0,0), j;
    p->low=32767;
    hinge(p,&root,o,BOX_ROLL,0,1,a[BOX_ROLL],0xffff);
    hinge(p,&root,o,BOX_PITCH,2,1,a[BOX_PITCH],0xffff);
    p->pt[SB_PELVIS]=o;
    place(p,BOX_PELVIS,root,o);
    /* Share forward flexion across the lower trunk and chest.
     * The chest angle is absolute relative to the pelvis. */
    I bend=a[SB_J_ABS]>0 ? a[SB_J_ABS]*2/5 : 0;
    r=root;
    rotate(&r,2,-bend);
    j=p->pt[SB_LUMBAR]=offset(o,&r,32,154,0);
    place(p,BOX_ABDOMEN,r,offset(o,&r,16,91,0));
    chest=root;
    /* For a 40/60 split the upper body's effective pivot lies
     * 60% of the way from the pelvis to the lumbar anchor. */
    hinge(p,&chest,bend ? scale(j,2458) : j,SB_J_ABS,2,-1,a[SB_J_ABS],0x03fc);
    p->pt[SB_CHEST]=offset(j,&chest,51,301,0);
    place(p,BOX_CHEST,chest,offset(j,&chest,41,264,0));
    j=p->pt[SB_NECK]=offset(j,&chest,32,494,0);
    r=chest;
    hinge(p,&r,j,SB_J_NECK,2,-1,a[SB_J_NECK],8);
    p->pt[SB_HEAD]=offset(j,&r,33,95,0);
    place(p,BOX_HEAD,r,p->pt[SB_HEAD]);
    for(side=0;side<2;side++) {
        int s=side?1:-1, id=BOX_R_UPPER+3*side;
        int pt=SB_R_SHOULDER+4*side, k=SB_J_R_PEC+4*side;
        j=p->pt[pt]=offset(p->pt[SB_CHEST],&chest,-19,65,s*224);
        r=chest;
        /* Blend out the guard's inward yaw as the arms lift.
         * Explicit pec adduction still brings the hands together. */
        I lift=clamp(a[k+1]-20*16,0,60*16);
        I yaw=a[k]-mul(range[k].guard*16,lift)/(60*16);
        hinge(p,&r,j,k,1,s,yaw,7u<<id);
        /* Clear the ribs in guard, then unwind the arm splay
         * before the extended arm reaches vertical. */
        rotate(&r,0,-s*clamp((180*16-a[k+1])/6,0,14*16));
        hinge(p,&r,j,k+1,2,1,a[k+1],7u<<id);
        place(p,id,r,offset(j,&r,0,-94,0));
        j=p->pt[pt+1]=offset(j,&r,0,-188,0);
        hinge(p,&r,j,k+2,2,1,a[k+2],6u<<id);
        place(p,id+1,r,offset(j,&r,0,-176,0));
        j=p->pt[pt+2]=offset(j,&r,0,-352,0);
        hinge(p,&r,j,k+3,2,1,a[k+3],4u<<id);
        p->pt[pt+3]=offset(j,&r,0,-84,0);
        place(p,id+2,r,p->pt[pt+3]);

        id=BOX_R_THIGH+3*side; pt=SB_R_HIP+4*side; k=SB_J_R_GLUTE+4*side;
        j=p->pt[pt]=offset(o,&root,32,-57,s*134);
        r=root;
        hinge(p,&r,j,k+1,2,1,a[k+1],7u<<id);
        hinge(p,&r,j,k,0,-s,a[k],7u<<id);
        place(p,id,r,offset(j,&r,0,-192,0));
        j=p->pt[pt+1]=offset(j,&r,0,-384,0);
        hinge(p,&r,j,k+2,2,-1,a[k+2],6u<<id);
        place(p,id+1,r,offset(j,&r,0,-176,0));
        j=p->pt[pt+2]=offset(j,&r,0,-352,0);
        hinge(p,&r,j,k+3,2,1,a[k+3],4u<<id);
        /* Keep the ankle over the heel, with a shallow toe drop. */
        p->pt[pt+3]=offset(j,&r,134,-24,0);
        place(p,id+2,r,offset(j,&r,65,-63,0));
    }
    for(i=0;i<BOX_COUNT;i++) {
        V c=p->box[i].center;
        x+=mul(c.x,mass[i]); y+=mul(c.y,mass[i]); z+=mul(c.z,mass[i]);
    }
    p->com=v(x>>7,y>>7,z>>7);
}

/* AABB broad phase, then both sets of face normals and all nine
 * edge cross products. Reject angular moves into non-neighbour boxes. */
static I radius(const SbBox *b,V h,V n)
{
    return q(mul(ab(dot(n,b->r.axis[0])),h.x)+
             mul(ab(dot(n,b->r.axis[1])),h.y)+
             mul(ab(dot(n,b->r.axis[2])),h.z));
}
static int separate(const Pose *p,int i,int j,V d,V n)
{
    if(ab(n.x)+ab(n.y)+ab(n.z)<64) return 0;
    return ab(dot(n,d)) >= radius(&p->box[i],half[i],n)+
                            radius(&p->box[j],half[j],n);
}
static int overlap(const Pose *p,int i,int j)
{
    const SbBox *a=&p->box[i], *b=&p->box[j];
    V d=sub(a->center,b->center), e=add(a->extent,b->extent);
    int k,l;
    if(ab(d.x)>=e.x || ab(d.y)>=e.y || ab(d.z)>=e.z) return 0;
    for(k=0;k<3;k++)
        if(separate(p,i,j,d,a->r.axis[k]) || separate(p,i,j,d,b->r.axis[k])) return 0;
    for(k=0;k<3;k++) for(l=0;l<3;l++)
        if(separate(p,i,j,d,cross(a->r.axis[k],b->r.axis[l]))) return 0;
    return 1;
}
static int adjacent(int i,int j)
{
    if(j<4) return j==i+1;
    if(i>=4) return j==i+1 && (i-4)/3==(j-4)/3;
    if((j-4)%3) return 0;
    return j<BOX_R_THIGH ? i==BOX_CHEST : i==BOX_PELVIS || i==BOX_ABDOMEN;
}
static int resolve(sb_box_motion *m,const I *old)
{
    int pass,i,j,k;
    for(pass=0;pass<3;pass++) {
        int blocked=0;
        for(i=0;i<BOX_COUNT;i++) for(j=i+1;j<BOX_COUNT;j++) {
            uint16_t pair;
            if(adjacent(i,j) || !overlap(&next,i,j)) continue;
            pair=(uint16_t)((1u<<i)|(1u<<j));
            for(k=0;k<SB_JOINT_COUNT;k++) {
                uint16_t bits=next.hinge[k].parts & pair;
                if(bits && bits!=pair && m->angle[k]!=old[k]) {
                    m->speed[k]=pass<2 ? m->speed[k]/2 : 0;
                    m->angle[k]=old[k]+m->speed[k];
                    blocked=1;
                }
            }
        }
        if(!blocked) return pass;
        build(&next,m->angle);
    }
    return pass;
}

/* Lowest support feature on an oriented box. Near-horizontal edges
 * carry a distributed load, with the centre of pressure projected
 * toward the mass centre instead of jumping between opposite corners. */
static V support(const Pose *p,int i)
{
    const SbBox *b=&p->box[i];
    V c=b->center, h=half[i];
    int k;
    for(k=0;k<3;k++) {
        V axis=b->r.axis[k];
        I w=k==0?h.x:k==1?h.y:h.z;
        I dist=ab(axis.y)<160 ? clamp(dot(sub(p->com,c),axis),-w,w) :
                                axis.y>0?-w:w;
        c=add(c,scale(axis,dist));
    }
    c.y=p->low;
    return c;
}
static void contacts(Pose *p)
{
    int i;
    I left=32767,right=-32767,back=32767,front=-32767;
    p->support=0;
    for(i=0;i<BOX_COUNT;i++) {
        const SbBox *b=&p->box[i];
        V c;
        if(b->center.y-b->extent.y>p->low+3) continue;
        c=support(p,i);
        if(c.x<back) back=c.x;
        if(c.x>front) front=c.x;
        if(c.z<left) left=c.z;
        if(c.z>right) right=c.z;
        p->support |= (uint16_t)(1u<<i);
    }
    p->contact=v(clamp(p->com.x,back,front),p->low,clamp(p->com.z,left,right));
}

static I lever(const Hinge *h,V c)
{
    V r=sub(c,h->pivot);
    return q(mul(h->axis.z,r.x)-mul(h->axis.x,r.z));
}

/* Diagonal articulated inertia. Sum gravity moments of the attached
 * boxes and the reaction from the supporting contacts. A suspended
 * assembly in free fall has no relative gravity torque. */
static I acceleration(int k)
{
    const Hinge *h=&pose.hinge[k];
    int i, n=0;
    L torque=0, inertia=0, load=0;
    for(i=0;i<BOX_COUNT;i++) {
        uint16_t bit=(uint16_t)(1u<<i);
        if(pose.support & bit) {
            ++n;
            if(h->parts & bit)
                load+=lever(h,k>=SB_JOINT_COUNT ? pose.contact : support(&pose,i));
        }
        if(h->parts & bit) {
            V center=pose.box[i].center, r=sub(center,h->pivot), b=half[i];
            V perpendicular=cross(h->axis,r);
            /* SbBox inertia about the local axes, then parallel axis.
             * Distances scaled by 16 to stay in 32 bits. */
            I x=perpendicular.x>>4,y=perpendicular.y>>4,z=perpendicular.z>>4;
            I u=dot(h->axis,pose.box[i].r.axis[0]);
            I w=dot(h->axis,pose.box[i].r.axis[1]);
            I a=dot(h->axis,pose.box[i].r.axis[2]);
            I xx=b.x>>4, yy=b.y>>4, zz=b.z>>4;
            L local=mul(xx,xx)+mul(yy,yy)+mul(zz,zz)-
                mul(q(mul(xx,u)),q(mul(xx,u)))-
                mul(q(mul(yy,w)),q(mul(yy,w)))-
                mul(q(mul(zz,a)),q(mul(zz,a)));
            I arm=(I)(mul(x,x)+mul(y,y)+mul(z,z)+local/3);
            inertia+=mul(mass[i],arm);
            torque-=mul(mass[i],lever(h,center));
        }
    }
    if(n) torque+=load*128/n;
    /* 9.8 m/s^2 at 60 Hz and 16 angle units/degree. */
    return clamp(torque*10/(inertia+16),-12,12);
}

static void publish(sb_body *b,const Pose *p,fx x,fx y,fx z)
{
    int i;
    for(i=0;i<SB_POINT_COUNT;i++) {
        sb_point *q=&b->points[i];
        q->px=q->x; q->py=q->y; q->pz=q->z;
        q->x=x+(fx)p->pt[i].x*64;
        q->y=y+(fx)p->pt[i].y*64;
        q->z=z+(fx)p->pt[i].z*64;
        q->contact=0;
    }
}
static void mark_contacts(sb_body *b,const Pose *p)
{
    static const uint8_t point[BOX_COUNT]={
        SB_PELVIS,SB_LUMBAR,SB_CHEST,SB_HEAD,
        SB_R_ELBOW,SB_R_WRIST,SB_R_HAND, SB_L_ELBOW,SB_L_WRIST,SB_L_HAND,
        SB_R_KNEE,SB_R_ANKLE,SB_R_FOOT, SB_L_KNEE,SB_L_ANKLE,SB_L_FOOT
    };
    int i;
    for(i=0;i<BOX_COUNT;i++)
        if(p->support & (1u<<i)) b->points[point[i]].contact=1;
}
void sb_boxes_init(sb_body *b,sb_box_motion *m)
{
    int i;
    sb_body_init(b);
    for(i=0;i<BOX_DOF;i++) {
        m->angle[i]=i<SB_JOINT_COUNT?range[i].guard*16:0;
        m->speed[i]=0;
        if(i<SB_JOINT_COUNT) m->last[i]=SB_HOLD;
    }
    m->rest_y=0; m->quiet=0; m->asleep=0; m->supported=1; m->vy=0;
    build(&pose,m->angle);
    contacts(&pose);
    publish(b,&pose,-FX_MILLI(31),-(fx)pose.low*64,0);
    mark_contacts(b,&pose);
    for(i=0;i<SB_POINT_COUNT;i++) {
        sb_point *p=&b->points[i];
        p->px=p->x; p->py=p->y; p->pz=p->z;
    }
}

static I motor(int j,int state,I angle)
{
    I target=16*(state==SB_CONTRACT?range[j].max:range[j].min);
    I cap=range[j].rate*16;
    if(j==SB_J_R_GLUTE || j==SB_J_L_GLUTE)
        target=16*(state==SB_CONTRACT?range[j].min:range[j].max);
    return clamp(target-angle,-cap,cap);
}

/* Track one material point per supporting box for static friction.
 * The same local coordinates are transformed in both poses. */
static V grip(void)
{
    int i,k,n=0;
    L dx=0,dz=0;
    for(i=0;i<BOX_COUNT;i++) if(pose.support & (1u<<i)) {
        V a=support(&pose,i), d=sub(a,pose.box[i].center);
        V b=next.box[i].center;
        for(k=0;k<3;k++)
            b=add(b,scale(next.box[i].r.axis[k],dot(d,pose.box[i].r.axis[k])));
        dx+=a.x-b.x; dz+=a.z-b.z; ++n;
    }
    return n?v(dx/n,0,dz/n):v(0,0,0);
}

/* Convert loaded knee travel to a bounded takeoff speed. Each planted
 * foot contributes separately, so kicking a free leg adds no impulse.
 * A straight knee or a stalled motor contributes nothing. */
static fx leg_drive(const sb_body *b,const sb_box_motion *m,const I *old)
{
    int side;
    fx drive=0;
    for(side=0;side<2;side++) {
        int foot=BOX_R_FOOT+3*side, knee=SB_J_R_KNEE+4*side;
        if((pose.support & (1u<<foot)) && b->joints[knee].state==SB_EXTEND &&
           m->speed[knee]<0) {
            I bend=clamp(old[knee]-20*16,0,70*16);
            drive+=mul(bend,2); /* up to 2240 Q16 units per foot */
        }
    }
    return drive;
}

void sb_boxes_step(sb_body *b,sb_box_motion *m)
{
    int i,changed=0, active=0, grounded;
    I old[BOX_DOF], maxspeed=0;
    const sb_point *root=&b->points[SB_PELVIS];
    fx x=root->x,y=root->y,z=root->z;
    for(i=0;i<SB_JOINT_COUNT;i++) {
        int state=b->joints[i].state;
        if(m->last[i]!=state) {
            m->last[i]=(uint8_t)state;
            changed=1;
        }
    }
    if(changed) { m->quiet=0; m->asleep=0; }
    if(m->asleep && y==m->rest_y) { b->step_count++; return; }
    m->asleep=0;
    build(&pose,m->angle);
    grounded=y+(fx)pose.low*64<=64 && m->vy<=0;
    if(grounded) contacts(&pose);
    else pose.support=0;
    for(i=0;i<BOX_DOF;i++) {
        int state=i<SB_JOINT_COUNT?b->joints[i].state:SB_RELAX;
        I speed=0, a=old[i]=m->angle[i];
        if(state==SB_RELAX) {
            I acc=grounded ? acceleration(i) : 0;
            /* Dissipate rocking faster once the torso is down. */
            I drag=!grounded ? 15 : pose.com.y-pose.low<450 ? 9 : 13;
            /* Preserve whole-body spin in flight. Joint friction still
             * damps relative motion within the rig. */
            if(i>=SB_JOINT_COUNT && !grounded &&
               (m->vy>0 || y+(fx)pose.low*64>FX_MILLI(14))) speed=m->speed[i];
            else speed=clamp((mul(m->speed[i],drag)/16)+acc,-80,80);
        } else if(state!=SB_HOLD) {
            speed=motor(i,state,a);
        }
        if(i<SB_JOINT_COUNT)
            m->angle[i]=clamp(a+speed,range[i].min*16,range[i].max*16);
        else {
            /* Wrap only the orientation. Differencing across this seam
             * would turn a small velocity into nearly a full turn. */
            I angle=a+speed;
            if(angle>=2880) angle-=5760;
            if(angle< -2880) angle+=5760;
            m->angle[i]=angle;
        }
        m->speed[i]=i<SB_JOINT_COUNT ? m->angle[i]-a : speed;
    }
    if(sb_substep_hook) sb_substep_hook();
    build(&next,m->angle);
    resolve(m,old);
    for(i=0;i<BOX_DOF;i++) {
        I speed=ab(m->speed[i]);
        if(speed>maxspeed) maxspeed=speed;
        if(i<SB_JOINT_COUNT && b->joints[i].state!=SB_RELAX && speed) active=1;
    }
    /* Free translation is at the mass centre, not at the pelvis. */
    m->vy+=b->gravity_step;
    y+=m->vy+(fx)(pose.com.y-next.com.y)*64;
    x+=(fx)(pose.com.x-next.com.x)*64;
    z+=(fx)(pose.com.z-next.com.z)*64;
    m->supported=y+(fx)next.low*64<=0;
    if(m->supported) {
        fx floor_y=-(fx)next.low*64;
        if(grounded) {
            V g=grip();
            x+=(fx)clamp(g.x-pose.com.x+next.com.x,-16,16)*64;
            z+=(fx)clamp(g.z-pose.com.z+next.com.z,-16,16)*64;
        }
        /* Only active extension can generate takeoff. Passive contact
         * has zero restitution and cannot pump the root velocity. */
        m->vy=0;
        if(grounded && active) {
            fx rise=floor_y-root->y+(fx)(next.com.y-pose.com.y)*64;
            fx drive=leg_drive(b,m,old);
            if(rise>FX_MILLI(8) || (rise>0 && drive)) {
                fx cap=drive ? FX_MILLI(82) : FX_MILLI(44);
                m->vy=rise+drive;
                if(m->vy>cap) m->vy=cap;
                /* Angular impulse from an off-centre push. Allow a
                 * neutral stance to jump upright. */
                if(drive) {
                    I arm=pose.contact.x-pose.com.x;
                    /* Ignore the first 28 cm of leverage so the standard
                     * two-turn crouch still launches vertically. */
                    I bias=arm-clamp(arm,-285,285);
                    I spin=(I)(mul(bias,(I)(m->vy>>4))/192);
                    m->speed[BOX_PITCH]=clamp(m->speed[BOX_PITCH]+spin,-128,128);
                }
            }
        }
        y=floor_y;
        contacts(&next);
    }
    publish(b,&next,x,y,z);
    if(m->supported) mark_contacts(b,&next);
    /* A pile can rock between contact corners indefinitely. Compare
     * potential energy over a window, tolerating brief contact gaps.
     * Sleep only on the floor, with no motor advancing. */
    if(!active && y+(fx)next.low*64<=FX_MILLI(14) && m->vy<=0) {
        fx height=y+(fx)next.com.y*64;
        if(!m->quiet) m->rest_y=height;
        if(++m->quiet>=32 && m->supported) {
            int still=maxspeed<=3 || (height<FX_MILLI(450) && maxspeed<=24);
            m->quiet=0;
            if(still && height>=m->rest_y-FX_MILLI(7) &&
                        height<=m->rest_y+FX_MILLI(7)) {
                m->asleep=1; m->rest_y=y;
                for(i=0;i<BOX_DOF;i++) m->speed[i]=0;
                for(i=0;i<SB_POINT_COUNT;i++) {
                    sb_point *p=&b->points[i];
                    p->px=p->x; p->py=p->y; p->pz=p->z;
                }
            }
        }
    } else m->quiet=0;
    b->step_count++;
}

int sb_boxes_preview(const sb_body *b,const sb_box_motion *m,int j,fx out[][3])
{
    I angle[BOX_DOF];
    int i,state;
    const sb_point *root=&b->points[SB_PELVIS];
    if(j<0 || j>=SB_JOINT_COUNT) return 0;
    state=b->joints[j].state;
    if(state!=SB_CONTRACT && state!=SB_EXTEND) return 0;
    for(i=0;i<BOX_DOF;i++) angle[i]=m->angle[i];
    for(i=0;i<5;i++) angle[j]+=motor(j,state,angle[j]);
    if(angle[j]==m->angle[j]) return 0;
    build(&next,angle);
    for(i=0;i<SB_POINT_COUNT;i++) {
        out[i][0]=root->x+(fx)next.pt[i].x*64;
        out[i][1]=root->y+(fx)next.pt[i].y*64;
        out[i][2]=root->z+(fx)next.pt[i].z*64;
    }
    return 1;
}
fx sb_boxes_bottom(const sb_body *b,const sb_box_motion *m)
{
    build(&next,m->angle);
    return b->points[SB_PELVIS].y+(fx)next.low*64;
}
