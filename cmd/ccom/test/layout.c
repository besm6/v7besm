#include <stdio.h>

/* The layout b6cc gives char members and char arrays, for layout.p2c: it fills
   one of these, and prints one P2C filled. */
struct s5 { char a, b, c, d, e; };
struct s66 { char f[32]; char s[32]; };
struct tar { char n[100]; char m[8]; char f; char l[100]; };
struct ci { char c; int i; };
union uc { int w; char c; };
struct mix { char a, b; int i; char c, d, e; };
struct d2 { char a[3][10]; char z; };
struct lay { struct s5 a; struct s66 b; struct tar t; struct ci c; union uc u; struct mix m; struct d2 d; };

void lfill(struct lay *p)
{
    p->a.a = 1; p->a.e = 2; p->b.f[31] = 3; p->b.s[0] = 4;
    p->t.n[99] = 5; p->t.m[0] = 6; p->t.f = 7; p->t.l[0] = 8; p->t.l[99] = 9;
    p->c.c = 10; p->c.i = 11; p->u.c = 12;
    p->m.a = 13; p->m.b = 14; p->m.i = 15; p->m.c = 16; p->m.e = 17;
    p->d.a[0][9] = 18; p->d.a[1][0] = 19; p->d.a[2][9] = 20; p->d.z = 21;
}

void lprint(struct lay *p)
{
    printf("c: %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
           p->a.a, p->a.e, p->b.f[31], p->b.s[0],
           p->t.n[99], p->t.m[0], p->t.f, p->t.l[0], p->t.l[99],
           p->c.c, p->c.i, p->u.c,
           p->m.a, p->m.b, p->m.i, p->m.c, p->m.e,
           p->d.a[0][9], p->d.a[1][0], p->d.a[2][9], p->d.z);
}

/* A member that begins mid-word and a row, passed as char pointers: copied
   into, handed back, and shown. */
void lcopy(char *dst, char *src)
{
    while ((*dst++ = *src++) != 0)
        ;
}

char *lrow(struct lay *p)
{
    return p->d.a[2];
}

void lshow(struct lay *p)
{
    printf("c: %s %s %s\n", p->t.l, p->d.a[1], p->d.a[2]);
}
