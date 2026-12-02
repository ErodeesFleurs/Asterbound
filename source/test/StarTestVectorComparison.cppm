export module star.test_vector_comparison;

export namespace Star {

struct ContextualVectorComparison {
    bool value;
    explicit operator bool() const {
        return value;
    }
    // Deliberately not negation: callers must test the contextual bool conversion.
    bool operator!() const {
        return value;
    }
};

}  // namespace Star
