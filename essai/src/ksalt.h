#pragma once
// Relecture d'une commande de camera (GET) avec d'autres dispositions de tampons, quand la
// disposition habituelle echoue (erreur 0x80070018 = ERROR_BAD_LENGTH vue pendant l'essai).
// Trois essais au plus, chacun journalise ; aucune attente.
#include <windows.h>
#include <ks.h>
#include <ksmedia.h>
#include "vcam_decls.h"

typedef void (*KsLogFn)(const wchar_t* fmt, ...);

// VIDEOPROCAMP et CAMERACONTROL ont la meme disposition : les types CAMERACONTROL servent aux deux.
// Rend S_OK et *value si une des dispositions a reussi, sinon le HRESULT du dernier essai.
inline HRESULT KsGetAlternatives(IKsControl* ks, const GUID& set, ULONG id, LONG* value, KsLogFn log, const wchar_t* who) {
    HRESULT hr, last = E_FAIL; bool got = false;
    ULONG ret;
    {   // 1. propriete nue (KSPROPERTY), donnees = structure complete
        KSPROPERTY prop{}; prop.Set = set; prop.Id = id; prop.Flags = KSPROPERTY_TYPE_GET;
        KSPROPERTY_CAMERACONTROL_S data{}; ret = 0;
        hr = ks->KsProperty(&prop, sizeof prop, &data, sizeof data, &ret);
        log(L"%ls : GET secours 1 (propriete nue) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof prop, (unsigned)sizeof data, (unsigned long)hr, (unsigned long)ret, (long)data.Value);
        if (SUCCEEDED(hr) && !got) { got = true; *value = data.Value; }
        last = hr;
    }
    {   // 2. structure complete, donnees = valeur seule (LONG)
        KSPROPERTY_CAMERACONTROL_S prop{}; prop.Property.Set = set; prop.Property.Id = id; prop.Property.Flags = KSPROPERTY_TYPE_GET;
        LONG data = 0; ret = 0;
        hr = ks->KsProperty(&prop.Property, sizeof prop, &data, sizeof data, &ret);
        log(L"%ls : GET secours 2 (valeur seule) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof prop, (unsigned)sizeof data, (unsigned long)hr, (unsigned long)ret, (long)data);
        if (SUCCEEDED(hr) && !got) { got = true; *value = data; }
        last = hr;
    }
    {   // 3. noeud 0 (KSP_NODE, KSPROPERTY_TYPE_TOPOLOGY), propriete et donnees = structure complete
        KSPROPERTY_CAMERACONTROL_NODE_S p{};
        p.NodeProperty.Property.Set = set; p.NodeProperty.Property.Id = id;
        p.NodeProperty.Property.Flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_TOPOLOGY; p.NodeProperty.NodeId = 0;
        ret = 0;
        hr = ks->KsProperty(&p.NodeProperty.Property, sizeof p, &p, sizeof p, &ret);
        log(L"%ls : GET secours 3 (noeud 0) : propriete %u o, donnees %u o, hr=0x%08lx, rendus %lu o, valeur %ld", who,
            (unsigned)sizeof p, (unsigned)sizeof p, (unsigned long)hr, (unsigned long)ret, (long)p.Value);
        if (SUCCEEDED(hr) && !got) { got = true; *value = p.Value; }
        last = hr;
    }
    return got ? S_OK : last;
}
