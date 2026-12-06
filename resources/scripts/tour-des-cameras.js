// Tour des caméras : enchaîne les plans 1 à 4 toutes les 8 secondes,
// seulement pendant le direct. Pratique pour l'attente ou une louange.
const plans = [1, 2, 3, 4];
const secondes = 8;

let i = 0;
regie.chaque(secondes * 1000, function () {
  if (!regie.enDirect()) return;
  i = (i + 1) % plans.length;
  regie.choisir(plans[i]);
  regie.enchainer();
});
regie.quandDirect(function (enDirect) {
  regie.log(enDirect ? "direct lancé : le tour commence" : "direct arrêté");
});
