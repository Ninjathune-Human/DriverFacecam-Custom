/* test_uimsg.c - modele de la fenetre : messages de la page, operations, message « etat ». */
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "uimsg.h"

#define J(s) s, strlen(s)
#define T0 1766800000000LL          /* une heure Unix en ms */

static image_vals vals(int a, int k, int l, int c)
{
    image_vals v;
    v.auto_bb = a; v.kelvin = k; v.luminosite = l; v.contraste = c; v.teinte = 0;
    return v;
}

static void nouveau(um_modele *m)
{
    um_init(m, "1.0.12");
    m->facecam = 1;
}

/* Le module diffuse un flux frais (etat.json ecrit a now). */
static void flux_frais(um_modele *m, long long now)
{
    m->etat_ok = 1;
    m->etat.flux = 1;
    m->etat.maj = now;
    m->etat.camera_ok = 1;
    m->etat.camera = vals(1, 4500, 128, 3);
}

/* Le module repond a l'operation id. */
static void reponse(um_modele *m, long long id, cmd_type t, op_etat e, const char *msg)
{
    m->etat_ok = 1;
    m->etat.op.id = id;
    m->etat.op.type = t;
    m->etat.op.etat = e;
    strcpy(m->etat.op.message, msg);
}

/* Etat affiche contient s ; json libere. */
static int contient(const um_modele *m, long long now, const char *s)
{
    char *j = um_etat_json(m, now);
    int ok = j && strstr(j, s) != NULL;
    if (!ok) printf("  etat : %s\n  attendu : %s\n", j ? j : "(null)", s);
    free(j);
    return ok;
}

static int proposer_sans_flux_frais_demande_le_lecteur(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    return um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a) == 0 && a.type == UA_COMMANDE
        && a.cmd.type == CMD_PROPOSER && a.cmd.id == T0 && a.lecteur == 1 && m.op_lecteur == 1;
}

static int proposer_avec_flux_frais_ne_le_demande_pas(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    flux_frais(&m, T0 - 400);
    return um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a) == 0 && a.type == UA_COMMANDE
        && a.cmd.type == CMD_PROPOSER && a.lecteur == 0 && m.op_lecteur == 0;
}

/* Proposition finie de cette fenetre : 5600 K, luminosite 132, contraste 6. */
static void proposition_finie(um_modele *m, um_action *a)
{
    nouveau(m);
    flux_frais(m, T0);
    m->reg.image.teinte = -20;
    um_appliquer(m, J("{\"t\":\"proposer\"}"), T0, a);
    reponse(m, a->cmd.id, CMD_PROPOSER, OP_FINI, "Proposition : 5600 K, luminosit\xc3\xa9 132, contraste 6");
    m->etat.op.a_avant = 1;
    m->etat.op.avant = vals(1, 4500, 128, 3);
    m->etat.op.a_prop = 1;
    m->etat.op.proposition = vals(0, 5600, 132, 6);
    um_tick(m, T0 + 1200);
}

static int garder_copie_la_proposition(void)
{
    um_modele m;
    um_action a;
    image_vals attendu = vals(0, 5600, 132, 6);
    proposition_finie(&m, &a);
    attendu.teinte = -20;
    return um_appliquer(&m, J("{\"t\":\"garder\"}"), T0 + 2000, &a) == 0 && a.type == UA_REGLAGES
        && m.reg.image_gardee && memcmp(&m.reg.image, &attendu, sizeof attendu) == 0;
}

static int etat_json_statut_absente_si_facecam_debranchee(void)
{
    um_modele m;
    nouveau(&m);
    flux_frais(&m, T0);
    m.facecam = 0;
    return contient(&m, T0, "\"statut\":\"absente\"");
}

static void test_brief(void)
{
    um_modele m;
    um_action a;
    long long op_depuis, now;
    char *j;
    nouveau(&m);
    CHECK(um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":5600,\"luminosite\":140,\"contraste\":5}"), 0, &a) == 0);
    CHECK(a.type == UA_REGLAGES && m.reg.image_gardee && m.reg.image.luminosite == 140);
    CHECK(proposer_sans_flux_frais_demande_le_lecteur() && proposer_avec_flux_frais_ne_le_demande_pas());
    CHECK(garder_copie_la_proposition());
    CHECK(um_appliquer(&m, J("{\"t\":"), 0, &a) == 0 && a.type == UA_RIEN);
    /* vigilance 3 : operation sans reponse */
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    op_depuis = m.op_depuis;
    now = op_depuis + 12001;
    CHECK(op_depuis == T0);
    um_tick(&m, op_depuis + 11999);
    CHECK(um_tick(&m, op_depuis + 12001) == 1);
    j = um_etat_json(&m, now);
    CHECK(j && strstr(j, "La cam\xc3\xa9ra ne r\xc3\xa9pond pas"));
    free(j);
    CHECK(etat_json_statut_absente_si_facecam_debranchee());
}

static void test_image(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    m.reg.ips = 30;
    CHECK(um_appliquer(&m, J("{\"t\":\"image\",\"auto\":true,\"kelvin\":6100,\"teinte\":-35,\"luminosite\":90,\"contraste\":7}"), T0, &a) == 0);
    CHECK(a.type == UA_REGLAGES && m.reg.image_gardee);
    CHECK(m.reg.image.auto_bb == 1 && m.reg.image.kelvin == 6100 && m.reg.image.teinte == -35);
    CHECK(m.reg.image.luminosite == 90 && m.reg.image.contraste == 7 && m.reg.ips == 30);
    /* bornes */
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":20000,\"teinte\":300,\"luminosite\":-4,\"contraste\":99}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.image.kelvin == RG_KELVIN_MAX && m.reg.image.teinte == RG_TEINTE_MAX);
    CHECK(m.reg.image.luminosite == 0 && m.reg.image.contraste == RG_CON_MAX && m.reg.image.auto_bb == 0);
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":1000,\"teinte\":-300,\"luminosite\":900,\"contraste\":-1}"), T0, &a);
    CHECK(m.reg.image.kelvin == RG_KELVIN_MIN && m.reg.image.teinte == -RG_TEINTE_MAX);
    CHECK(m.reg.image.luminosite == RG_LUM_MAX && m.reg.image.contraste == 0);
    /* seule la teinte change : les quatre commandes de la camera sont enregistrees avec elle */
    nouveau(&m);
    CHECK(!m.reg.image_gardee);
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":true,\"kelvin\":3200,\"teinte\":12,\"luminosite\":128,\"contraste\":3}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.image_gardee && m.reg.image.teinte == 12 && m.reg.image.auto_bb == 1);
    /* message image incomplet : rien */
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":true}"), T0, &a);
    CHECK(a.type == UA_RIEN && !m.reg.image_gardee);
}

static void test_ips_reinitialiser_correction(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    CHECK(m.reg.ips == 60);
    um_appliquer(&m, J("{\"t\":\"ips\",\"valeur\":30}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.ips == 30 && !m.reg.image_gardee);
    um_appliquer(&m, J("{\"t\":\"ips\",\"valeur\":45}"), T0, &a);
    CHECK(a.type == UA_RIEN && m.reg.ips == 30);
    um_appliquer(&m, J("{\"t\":\"ips\",\"valeur\":60}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.ips == 60);
    um_appliquer(&m, J("{\"t\":\"ips\",\"valeur\":30}"), T0, &a);
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":5600,\"teinte\":40,\"luminosite\":140,\"contraste\":5}"), T0, &a);
    CHECK(um_appliquer(&m, J("{\"t\":\"reinitialiser\"}"), T0, &a) == 0 && a.type == UA_REGLAGES);
    CHECK(m.reg.image_gardee && m.reg.image.auto_bb == RG_DEF_AUTO && m.reg.image.kelvin == RG_DEF_KELVIN);
    CHECK(m.reg.image.luminosite == RG_DEF_LUM && m.reg.image.contraste == RG_DEF_CON);
    CHECK(m.reg.image.teinte == RG_DEF_TEINTE && m.reg.ips == 30);
    um_appliquer(&m, J("{\"t\":\"masquage\",\"actif\":false}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.masquage == 0);
    um_appliquer(&m, J("{\"t\":\"masquage\",\"actif\":true}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.masquage == 1);
    um_appliquer(&m, J("{\"t\":\"masquage\"}"), T0, &a);
    CHECK(a.type == UA_RIEN && m.reg.masquage == 1);
    um_appliquer(&m, J("{\"t\":\"lissage\",\"force\":35}"), T0, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.lissage == 35);
    um_appliquer(&m, J("{\"t\":\"lissage\",\"force\":140}"), T0, &a);
    CHECK(m.reg.lissage == 100);
    um_appliquer(&m, J("{\"t\":\"lissage\",\"force\":-3}"), T0, &a);
    CHECK(m.reg.lissage == 0);
    um_appliquer(&m, J("{\"t\":\"lissage\",\"force\":\"x\"}"), T0, &a);
    CHECK(a.type == UA_RIEN && m.reg.lissage == 0);
}

static void test_messages_divers(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    CHECK(um_appliquer(&m, J("{\"t\":\"inconnu\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("[1,2]"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"pret\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"desinstaller\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"maj\"}"), T0, &a) == 0 && a.type == UA_RIEN);    /* aucune version annoncee */
    strcpy(m.maj.version, "1.0.13");
    CHECK(um_appliquer(&m, J("{\"t\":\"maj\"}"), T0, &a) == 0 && a.type == UA_MAJ);
    m.maj.version[0] = 0;
    /* hauteur du contenu de la page : la fenetre s'y ajuste, bornee */
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":742}"), T0, &a) == 0 && a.type == UA_HAUTEUR && a.hauteur == 742
          && a.vue == 0);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":742,\"vue\":680}"), T0, &a) == 0 && a.hauteur == 742
          && a.vue == 680);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":742,\"vue\":0}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":742,\"vue\":-3}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":742,\"vue\":\"x\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":99999}"), T0, &a) == 0 && a.hauteur == 4000);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\",\"px\":-5}"), T0, &a) == 0 && a.hauteur == 200);
    CHECK(um_appliquer(&m, J("{\"t\":\"hauteur\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(&m, NULL, 0, T0, &a) == 0 && a.type == UA_RIEN);
    CHECK(um_appliquer(NULL, J("{\"t\":\"pret\"}"), T0, &a) == -1);
    CHECK(um_appliquer(&m, J("{\"t\":\"pret\"}"), T0, NULL) == -1);
}

static void test_ids(void)
{
    um_modele m;
    um_action a;
    long long id1;
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0, &a);
    CHECK(a.type == UA_COMMANDE && a.cmd.type == CMD_ETALONNER && a.cmd.id == T0 && a.lecteur == 1);
    id1 = a.cmd.id;
    /* une operation en cours : pas de seconde */
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0 + 10, &a);
    CHECK(a.type == UA_RIEN);
    reponse(&m, id1, CMD_ETALONNER, OP_FINI, "54 pixels chauds trouv\xc3\xa9s");
    um_tick(&m, T0 + 20);
    /* horloge qui recule : id strictement croissant */
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0 - 5000, &a);
    CHECK(a.type == UA_COMMANDE && a.cmd.id == id1 + 1);
    /* id lu dans etat.json (fenetre precedente) : on part au-dessus */
    nouveau(&m);
    flux_frais(&m, T0);
    reponse(&m, T0 + 90000, CMD_PROPOSER, OP_FINI, "ancienne");
    um_tick(&m, T0);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    CHECK(a.type == UA_COMMANDE && a.cmd.id == T0 + 90001);
}

static void test_operations_affichees(void)
{
    um_modele m;
    um_action a;
    long long id;
    nouveau(&m);
    flux_frais(&m, T0);
    /* operation laissee par une fenetre precedente : pas affichee */
    reponse(&m, T0 - 60000, CMD_PROPOSER, OP_FINI, "ancienne");
    um_tick(&m, T0);
    CHECK(contient(&m, T0, "\"op\":null"));
    /* envoyee, pas encore prise : en cours */
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    id = a.cmd.id;
    CHECK(contient(&m, T0, "\"op\":{\"type\":\"proposer\",\"etat\":\"en_cours\""));
    /* prise par le module */
    reponse(&m, id, CMD_PROPOSER, OP_EN_COURS, "Proposition en cours");
    CHECK(um_tick(&m, T0 + 500) == 1);
    CHECK(contient(&m, T0 + 500, "\"etat\":\"en_cours\",\"message\":\"Proposition en cours\""));
    CHECK(um_tick(&m, T0 + 600) == 0);
    /* le module finit au-dela du delai local : son resultat l'emporte */
    um_tick(&m, T0 + 12500);
    CHECK(contient(&m, T0 + 12500, "ne r\xc3\xa9pond pas"));
    reponse(&m, id, CMD_PROPOSER, OP_ECHEC, "Image trop sombre");
    um_tick(&m, T0 + 13000);
    CHECK(contient(&m, T0 + 13000, "\"etat\":\"echec\",\"message\":\"Image trop sombre\""));
}

static void test_proposition(void)
{
    um_modele m;
    um_action a;
    proposition_finie(&m, &a);
    /* curseurs sur la proposition, teinte des reglages */
    CHECK(contient(&m, T0 + 1200, "\"image\":{\"auto\":false,\"kelvin\":5600,\"teinte\":-20,\"luminosite\":132,\"contraste\":6}"));
    CHECK(contient(&m, T0 + 1200, "\"op\":{\"type\":\"proposer\",\"etat\":\"fini\""));
    /* le lecteur reste ouvert tant que la proposition attend Garder ou Annuler */
    m.op_lecteur = 1;
    CHECK(!um_lecteur_a_fermer(&m, T0 + 60000));
    /* annuler : commande, etat affiche sans operation */
    m.etat.maj = T0 - 10000;                        /* plus de flux frais */
    CHECK(um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 2000, &a) == 0 && a.type == UA_COMMANDE);
    CHECK(a.cmd.type == CMD_ANNULER && a.lecteur == 1);
    CHECK(contient(&m, T0 + 2000, "\"op\":null"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 3500));
    reponse(&m, a.cmd.id, CMD_ANNULER, OP_FINI, "R\xc3\xa9glages r\xc3\xa9tablis");
    m.etat.camera = vals(1, 4500, 128, 3);
    um_tick(&m, T0 + 2400);
    CHECK(contient(&m, T0 + 2400, "\"op\":null"));
    CHECK(contient(&m, T0 + 2400, "\"image\":{\"auto\":true,\"kelvin\":4500,\"teinte\":-20,\"luminosite\":128,\"contraste\":3}"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 3399));
    CHECK(um_lecteur_a_fermer(&m, T0 + 3400));
    /* plus rien a annuler ni a garder */
    um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 4000, &a);
    CHECK(a.type == UA_RIEN);
    um_appliquer(&m, J("{\"t\":\"garder\"}"), T0 + 4000, &a);
    CHECK(a.type == UA_RIEN);

    /* garder : plus d'operation affichee, lecteur ferme 1 s apres */
    proposition_finie(&m, &a);
    m.op_lecteur = 1;
    um_appliquer(&m, J("{\"t\":\"garder\"}"), T0 + 5000, &a);
    CHECK(a.type == UA_REGLAGES);
    CHECK(contient(&m, T0 + 5000, "\"op\":null"));
    CHECK(contient(&m, T0 + 5000, "\"image\":{\"auto\":false,\"kelvin\":5600,\"teinte\":-20,\"luminosite\":132,\"contraste\":6}"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 5999) && um_lecteur_a_fermer(&m, T0 + 6000));
    um_appliquer(&m, J("{\"t\":\"garder\"}"), T0 + 7000, &a);
    CHECK(a.type == UA_RIEN);

    /* un reglage d'image pendant la proposition la remplace */
    proposition_finie(&m, &a);
    um_appliquer(&m, J("{\"t\":\"image\",\"auto\":false,\"kelvin\":5600,\"teinte\":-20,\"luminosite\":150,\"contraste\":6}"), T0 + 3000, &a);
    CHECK(a.type == UA_REGLAGES && m.reg.image.luminosite == 150);
    CHECK(contient(&m, T0 + 3000, "\"op\":null"));
    um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 3100, &a);
    CHECK(a.type == UA_RIEN);

    /* le lissage pendant la proposition ne la touche pas */
    proposition_finie(&m, &a);
    um_appliquer(&m, J("{\"t\":\"lissage\",\"force\":20}"), T0 + 3000, &a);
    CHECK(a.type == UA_REGLAGES && !m.reg.image_gardee);
    CHECK(contient(&m, T0 + 3000, "\"etat\":\"fini\""));

    /* garder sans proposition finie : rien */
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    um_appliquer(&m, J("{\"t\":\"garder\"}"), T0 + 100, &a);
    CHECK(a.type == UA_RIEN && !m.reg.image_gardee);
    um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 200, &a);
    CHECK(a.type == UA_COMMANDE && a.cmd.type == CMD_ANNULER);   /* annuler une proposition en cours */
}

static void test_etalonnage(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    m.pixels = 54;
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0, &a);
    CHECK(m.op_lecteur == 1);
    CHECK(contient(&m, T0, "\"op\":{\"type\":\"etalonner\",\"etat\":\"en_cours\""));
    reponse(&m, a.cmd.id, CMD_ETALONNER, OP_FINI, "61 pixels chauds trouv\xc3\xa9s");
    m.etat.op.pixels = 61;
    CHECK(!um_lecteur_a_fermer(&m, T0 + 3000));
    CHECK(um_tick(&m, T0 + 3000) == 1 && m.relire_pixels == 1);
    CHECK(contient(&m, T0 + 3000, "\"op\":{\"type\":\"etalonner\",\"etat\":\"fini\",\"message\":\"61 pixels chauds trouv\xc3\xa9s\"}"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 3999) && um_lecteur_a_fermer(&m, T0 + 4000));
    /* echec : pas de relecture, lecteur ferme aussi */
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0, &a);
    reponse(&m, a.cmd.id, CMD_ETALONNER, OP_ECHEC, "Objectif pas couvert");
    um_tick(&m, T0 + 2000);
    CHECK(m.relire_pixels == 0 && um_lecteur_a_fermer(&m, T0 + 3000));
    /* delai depasse : echec affiche, lecteur ferme 1 s apres */
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0, &a);
    um_tick(&m, T0 + 12001);
    CHECK(contient(&m, T0 + 12001, "\"op\":{\"type\":\"etalonner\",\"etat\":\"echec\",\"message\":\"La cam\xc3\xa9ra ne r\xc3\xa9pond pas\"}"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 13000) && um_lecteur_a_fermer(&m, T0 + 13001));
}

static void test_facecam_debranchee_pendant_proposition(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    flux_frais(&m, T0);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    reponse(&m, a.cmd.id, CMD_PROPOSER, OP_EN_COURS, "Proposition en cours");
    um_tick(&m, T0 + 500);
    m.facecam = 0;                      /* etat.json n'est plus ecrit */
    um_tick(&m, T0 + 6000);
    CHECK(contient(&m, T0 + 6000, "\"etat\":\"en_cours\""));
    CHECK(um_tick(&m, T0 + 12500) == 1);
    CHECK(contient(&m, T0 + 12500, "\"statut\":\"absente\""));
    CHECK(contient(&m, T0 + 12500, "\"op\":{\"type\":\"proposer\",\"etat\":\"echec\",\"message\":\"La cam\xc3\xa9ra ne r\xc3\xa9pond pas\"}"));
    /* nouvelle proposition possible apres l'echec */
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0 + 13000, &a);
    CHECK(a.type == UA_COMMANDE);
}

static void test_annuler_sans_reponse(void)
{
    um_modele m;
    um_action a;
    proposition_finie(&m, &a);
    um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 2000, &a);
    um_tick(&m, T0 + 14001);
    /* echec montre dans la section Image */
    CHECK(contient(&m, T0 + 14001, "\"op\":{\"type\":\"proposer\",\"etat\":\"echec\",\"message\":\"La cam\xc3\xa9ra ne r\xc3\xa9pond pas\"}"));
}

static void test_etat_json(void)
{
    um_modele m;
    char *j;
    nouveau(&m);
    m.pixels = 54;
    m.relance = 1;
    m.reg.lissage = 45;
    m.reg.masquage = 0;
    m.reg.ips = 30;
    j = um_etat_json(&m, T0);
    CHECK_STR(j, "{\"t\":\"etat\",\"statut\":\"active\",\"flux\":false,\"version\":\"1.0.12\","
                 "\"image\":{\"auto\":true,\"kelvin\":3200,\"teinte\":0,\"luminosite\":128,\"contraste\":3},"
                 "\"ips\":30,\"lissage\":45,\"masquage\":false,\"pixels\":54,\"relance\":true,\"op\":null,\"maj\":null,"
                 "\"recherche\":{\"en_cours\":false,\"texte\":\"\"}}");
    free(j);
    /* camera connue sans image gardee : valeurs de la camera ; flux frais */
    flux_frais(&m, T0 - 100);
    CHECK(contient(&m, T0, "\"flux\":true"));
    CHECK(contient(&m, T0, "\"image\":{\"auto\":true,\"kelvin\":4500,\"teinte\":0,\"luminosite\":128,\"contraste\":3}"));
    CHECK(contient(&m, T0 + 2000, "\"flux\":false"));
    /* image gardee : valeurs gardees */
    m.reg.image_gardee = 1;
    m.reg.image = vals(0, 5600, 140, 5);
    m.reg.image.teinte = 8;
    CHECK(contient(&m, T0, "\"image\":{\"auto\":false,\"kelvin\":5600,\"teinte\":8,\"luminosite\":140,\"contraste\":5}"));
    /* gel recent, sans relance */
    m.etat.gel = 1;
    m.relance = 0;
    CHECK(contient(&m, T0, "\"statut\":\"gelee\""));
    CHECK(contient(&m, T0, "\"relance\":false"));
    /* mise a jour disponible */
    strcpy(m.maj.version, "1.0.13");
    CHECK(contient(&m, T0, "\"maj\":{\"version\":\"1.0.13\",\"libelle\":\"Mettre \xc3\xa0 jour vers v1.0.13\","
                           "\"actif\":true}"));
    /* etat.json illisible : camera non utilisee */
    nouveau(&m);
    m.etat.camera_ok = 1;
    m.etat.camera = vals(0, 9000, 10, 1);
    CHECK(contient(&m, T0, "\"kelvin\":3200"));
}

static void test_tick(void)
{
    um_modele m;
    nouveau(&m);
    CHECK(um_tick(&m, T0) == 1);           /* premier etat */
    CHECK(um_tick(&m, T0 + 500) == 0);
    m.facecam = 0;
    CHECK(um_tick(&m, T0 + 1000) == 1);
    CHECK(um_tick(&m, T0 + 1500) == 0);
    flux_frais(&m, T0 + 1500);
    m.facecam = 1;
    CHECK(um_tick(&m, T0 + 1600) == 1);
    CHECK(um_tick(&m, T0 + 3500) == 1);    /* flux plus frais */
    CHECK(um_tick(&m, T0 + 4000) == 0);
}

/* Lecteur ferme : etat.json peut encore montrer son flux comme frais pendant FRAIS_MS (1,5 s). */
static void test_lecteur_ferme(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0, &a);
    reponse(&m, a.cmd.id, CMD_ETALONNER, OP_FINI, "54 pixels chauds trouv\xc3\xa9s");
    flux_frais(&m, T0 + 3000);
    um_tick(&m, T0 + 3000);
    CHECK(um_lecteur_a_fermer(&m, T0 + 4000));
    um_lecteur_ferme(&m, T0 + 4000);
    CHECK(m.op_lecteur == 0 && !um_lecteur_a_fermer(&m, T0 + 4100));
    flux_frais(&m, T0 + 3900);                      /* dernier etat ecrit pendant notre lecture */
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0 + 4300, &a);
    CHECK(a.type == UA_COMMANDE && a.lecteur == 1 && m.op_lecteur == 1);
    /* plus tard, un flux frais est celui d'une autre application */
    nouveau(&m);
    um_lecteur_ferme(&m, T0);
    flux_frais(&m, T0 + 1900);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0 + 2000, &a);
    CHECK(a.type == UA_COMMANDE && a.lecteur == 0);
}

/* Lecteur impossible a ouvrir : echec affiche tout de suite, nouvelle operation possible. */
static void test_echec_local(void)
{
    um_modele m;
    um_action a;
    nouveau(&m);
    um_appliquer(&m, J("{\"t\":\"proposer\"}"), T0, &a);
    um_echec(&m, T0 + 10, "Facecam corrig\xc3\xa9" "e impossible \xc3\xa0 ouvrir");
    CHECK(um_tick(&m, T0 + 20) == 1);
    CHECK(contient(&m, T0 + 20, "\"op\":{\"type\":\"proposer\",\"etat\":\"echec\",\"message\":\"Facecam corrig\xc3\xa9" "e impossible \xc3\xa0 ouvrir\"}"));
    CHECK(!um_lecteur_a_fermer(&m, T0 + 1009) && um_lecteur_a_fermer(&m, T0 + 1010));
    um_appliquer(&m, J("{\"t\":\"annuler\"}"), T0 + 100, &a);
    CHECK(a.type == UA_RIEN);
    um_appliquer(&m, J("{\"t\":\"etalonner\"}"), T0 + 100, &a);
    CHECK(a.type == UA_COMMANDE);
    /* sans operation : rien */
    nouveau(&m);
    um_echec(&m, T0, "x");
    CHECK(contient(&m, T0, "\"op\":null"));
}

#define ELLIPSE "\xe2\x80\xa6"

static void libelle(const um_modele *m, const char *attendu)
{
    char t[96];
    um_maj_libelle(&m->maj, t, sizeof t);
    CHECK_STR(t, attendu);
}

static void texte(const um_modele *m, const char *attendu)
{
    char t[128];
    um_recherche_texte(&m->maj, t, sizeof t);
    CHECK_STR(t, attendu);
}

/* Appli residente : icone, echeances, ligne de mise a jour, recherche a la main. */
static void test_mise_a_jour(void)
{
    um_modele m;
    um_action a;
    char t[8];
    /* recherche 60 s apres le demarrage, puis une fois par jour */
    CHECK(UM_RECHERCHE_PREMIERE_MS == 60000u && UM_RECHERCHE_JOUR_MS == 86400000u);
    /* icone : barre sombre 2, claire 3 ; avec le point de mise a jour 4 et 5 */
    CHECK(um_icone(0, 0) == 2 && um_icone(1, 0) == 3 && um_icone(0, 1) == 4 && um_icone(1, 1) == 5);

    nouveau(&m);
    libelle(&m, "");                                 /* aucune version : pas de ligne */
    CHECK(contient(&m, T0, "\"maj\":null"));
    strcpy(m.maj.version, "1.0.17");
    libelle(&m, "Mettre \xc3\xa0 jour vers v1.0.17");
    m.maj.phase = UM_MAJ_TELECHARGEMENT;
    m.maj.pourcent = -1;
    libelle(&m, "T\xc3\xa9l\xc3\xa9" "chargement" ELLIPSE);
    m.maj.pourcent = 42;
    libelle(&m, "T\xc3\xa9l\xc3\xa9" "chargement" ELLIPSE " 42\xc2\xa0%");
    CHECK(contient(&m, T0, "\"maj\":{\"version\":\"1.0.17\",\"libelle\":\"T\xc3\xa9l\xc3\xa9" "chargement" ELLIPSE
                           " 42\xc2\xa0%\",\"actif\":false}"));
    CHECK(um_appliquer(&m, J("{\"t\":\"maj\"}"), T0, &a) == 0 && a.type == UA_RIEN);   /* deja en cours */
    m.maj.phase = UM_MAJ_INSTALLATION;
    libelle(&m, "Installation" ELLIPSE);
    CHECK(um_appliquer(&m, J("{\"t\":\"maj\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    um_maj_libelle(&m.maj, t, sizeof t);            /* tampon court : coupe, termine */
    CHECK(strlen(t) < sizeof t);

    /* recherche a la main : une a la fois, puis son resultat */
    nouveau(&m);
    texte(&m, "");
    CHECK(um_appliquer(&m, J("{\"t\":\"rechercher\"}"), T0, &a) == 0 && a.type == UA_RECHERCHER);
    CHECK(m.maj.recherche == UM_RECH_EN_COURS && contient(&m, T0, "\"recherche\":{\"en_cours\":true,\"texte\":\"\"}"));
    CHECK(um_appliquer(&m, J("{\"t\":\"rechercher\"}"), T0, &a) == 0 && a.type == UA_RIEN);
    um_recherche_finie(&m.maj, 1, NULL);
    CHECK(m.maj.recherche == UM_RECH_A_JOUR && m.maj.version[0] == 0);
    texte(&m, "DriverFacecam est \xc3\xa0 jour.");
    CHECK(contient(&m, T0, "\"recherche\":{\"en_cours\":false,\"texte\":\"DriverFacecam est \xc3\xa0 jour.\"}"));
    um_appliquer(&m, J("{\"t\":\"rechercher\"}"), T0, &a);
    um_recherche_finie(&m.maj, 0, NULL);
    texte(&m, "Recherche impossible : v\xc3\xa9rifie la connexion \xc3\xa0 Internet.");
    um_appliquer(&m, J("{\"t\":\"rechercher\"}"), T0, &a);
    um_recherche_finie(&m.maj, 1, "1.0.17");
    CHECK(m.maj.recherche == UM_RECH_DISPONIBLE && strcmp(m.maj.version, "1.0.17") == 0);
    texte(&m, "Mise \xc3\xa0 jour disponible : v1.0.17.");

    /* recherche automatique : version notee, aucun resultat affiche */
    nouveau(&m);
    um_recherche_finie(&m.maj, 1, "1.0.17");
    CHECK(m.maj.recherche == UM_RECH_AUCUNE && strcmp(m.maj.version, "1.0.17") == 0);
    um_recherche_finie(&m.maj, 0, NULL);
    CHECK(m.maj.recherche == UM_RECH_AUCUNE && strcmp(m.maj.version, "1.0.17") == 0);
    texte(&m, "");
    /* pendant l'operation, une version plus recente ne remplace pas celle qui s'installe */
    m.maj.phase = UM_MAJ_TELECHARGEMENT;
    um_recherche_finie(&m.maj, 1, "1.0.18");
    CHECK(strcmp(m.maj.version, "1.0.17") == 0);
    um_recherche_finie(NULL, 1, NULL);
}

int main(void)
{
    test_brief();
    test_image();
    test_ips_reinitialiser_correction();
    test_messages_divers();
    test_ids();
    test_operations_affichees();
    test_proposition();
    test_etalonnage();
    test_facecam_debranchee_pendant_proposition();
    test_annuler_sans_reponse();
    test_etat_json();
    test_tick();
    test_lecteur_ferme();
    test_echec_local();
    test_mise_a_jour();
    FIN("test_uimsg");
}
