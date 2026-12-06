// Minuteur avant le direct : un compte à rebours à l'écran, puis le plan 1.
// Changez la durée ici (en minutes).
const minutes = 5;

let reste = minutes * 60;
const n = regie.nouveauTexte("Le direct commence dans " + minutes + ":00", "centre");
regie.afficher(n);
const id = regie.chaque(1000, function () {
  reste -= 1;
  const m = Math.floor(reste / 60), s = reste % 60;
  regie.texte(n, "Le direct commence dans " + m + ":" + (s < 10 ? "0" : "") + s);
  if (reste <= 0) {
    regie.arreter(id);
    regie.retirer(n);
    regie.plan(1);
    regie.log("minuteur terminé, plan 1 à l'antenne");
  }
});
