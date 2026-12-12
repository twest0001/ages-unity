# Calc formulas

| Syntax | Meaning |
|---|---|
| `Source.X`, `Target.X` | Current value of attribute `X` |
| `Base(Target.X)`, `Bonus(Source.X)` | Base value; current minus base |
| `Snapshot(Source.X)` | Captured when the effect is created |
| `Level`, `Stacks`, `AbilityLevel`, `Duration`, `Period` | Of the effect being evaluated |
| `Meta` | The meta attribute being consumed (meta rules) |
| `SetByCaller("Tag")` | A value the caller put on the spec |
| `Curve("Row", x)` | A curve row at `x` (list the table on the asset) |
| `HasTag(Source, "Tag")`, `Target`, `Spec` | 1 or 0 |
| `Random()` | 0 to 1 from the world's seeded generator (not in per-actor updates) |
| `+ - * /`, `< <= > >= == !=`, `and or not` | Division by (almost) zero gives 0 |
| `if(c, a, b)`, `min max clamp lerp abs floor ceil round sqrt`, `pow(x, 2)` | `pow` takes a constant whole exponent |

A magnitude or can-apply formula is one expression. An execution or meta rule is up to eight lines:

```
# the shield takes damage first
Mod(Shield, Add) = -min(Target.Shield, Meta)
Mod(Health, Add) = -(Meta - min(Target.Shield, Meta))
```

Operations: `Add`, `Mul`, `Div`, `Override`, `MulCompound`, `AddFinal`.
